#!/usr/bin/env python3
"""Integration checks against the user's installed, unmodified OMSI data.

Only invokes the local native executable. Never starts Wine, Steam or OMSI.
"""

import argparse
from collections import Counter
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

BASE = Path(__file__).resolve().parents[1]


def require(condition, description):
    if not condition:
        raise RuntimeError(description)


def test(game, exe, all_lines):
    vehicles = game / "Vehicles"
    folder = vehicles / "MAN_SD202"
    depot = folder / "Grundorf.hof"
    grundorf = game / "maps/Grundorf/TTData"
    line = grundorf / "76.ttl"
    tickets = game / "TicketPacks/Berlin_1/Berlin_1.otp"
    counts = Counter()
    notes = set()

    def run(*args):
        result = subprocess.run([str(exe), *map(str, args)], text=True, capture_output=True, timeout=45)
        require(result.returncode == 0, f"{args} exited {result.returncode}\n{result.stderr[-1000:]}")
        for item in result.stderr.splitlines():
            if item.startswith("note:"):
                notes.add(item)
            else:
                raise RuntimeError(f"{args}: {item}")
        return result.stdout

    def evaluate(expression, *args):
        output = run("eval", expression, *args, "--strict")
        return dict(line.split("=", 1) for line in output.splitlines() if "=" in line)

    families = [vehicles / name for name in ("MAN_SD200", "MAN_SD202", "MAN_NL_NG")]
    for family in families:
        buses = sorted(family.glob("*.bus"))
        require(buses, f"No .bus files in {family}")
        for bus in buses:
            counts["vehicles"] += 1
            parent = ["--parent", bus.with_name(bus.name.replace("_trail", "_main"))] if "_trail" in bus.name else []
            for mode in ([], ["--ai"]):
                output = run("run", bus, "--frames", 40, "--number", 3899, "--strict", "--hof", depot, *parent, *mode)
                require("0 unhandled callback types" in output, f"Unresolved callbacks in {bus}")
                require(re.search(r"[1-9]\d* instructions", output), f"No execution in {bus}")
                counts["frame_runs"] += 1
        for hof in sorted(family.glob("*.hof")):
            evaluate("7601 (M.V.GetRouteIndex)", "--hof", hof)
            counts["depots"] += 1

    output = run("run", folder / "MAN_D92.bus", "--number", 3899, "--frames", 240,
                 "--set", "cp_schluessel_trans=1", "--trigger", "kw_batterietrennschalter",
                 "--at", "30:kw_m_enginestart", "--at", "160:kw_m_enginestart_off",
                 "--at", "170:horn", "--at", "180:horn_off", "--at", "215:parking_brake_release",
                 "--get", "elec_busbar_main", "--get", "engine_on", "--get", "engine_n",
                 "--get", "bremse_feststell", "--hof", depot, "--tickets", tickets,
                 "--schedule", line, "--events", "--strict")
    values = dict(line.split("=", 1) for line in output.splitlines() if "=" in line)
    require(values["elec_busbar_main"] == values["engine_on"] == "1", "D92 failed to start")
    require(450 < float(values["engine_n"]) < 850, "D92 did not reach idle")
    require(values["bremse_feststell"] == "0", "D92 failed to release parking brake")
    require(0 <= output.find("sound ev_hupe_an") < output.find("sound ev_hupe_aus"), "D92 horn sequence")
    print("MAN D92 after 240 frames")
    print(output.strip())

    n = evaluate("7601 (M.V.GetRouteIndex) (M.V.GetBusstopCount)", "--hof", depot)
    require(n["number"] == "7", "unexpected HOF route length")
    n = evaluate("7601 (M.V.GetRouteIndex) (M.V.GetRouteTerminusIndex) (M.V.GetTerminusCode)", "--hof", depot)
    require(n["number"] == "105", "unexpected route destination")
    n = evaluate("(M.V.GetTTBusstopCount) (M.V.GetTTLineString)", "--schedule", line)
    require(n == {"number": "8", "string": '"76"'}, "unexpected Grundorf line")
    n = evaluate("(M.V.GetTTTerminusIndex) (M.V.GetTerminusCode) (M.V.GetTTBusstopIndex) (M.V.GetTTBusstopName)",
                 "--schedule", line, "--next-stop", 2, "--hof", depot)
    require(n == {"number": "105", "string": '"Nordspitze"'}, "unexpected schedule destination or next stop")
    n = evaluate("0 (M.V.GetTTBusstopDep) 7 (M.V.GetTTBusstopArr) -", "--schedule", line)
    require(n["number"] == "-420", "expected a seven-minute trip")
    n = evaluate("0 (M.V.GetTicketName) 0 (M.V.GetTicketValue)", "--tickets", tickets)
    require(n["string"] == '"Fahrschein Nor"' and math.isclose(float(n["number"]), 2.7, abs_tol=.001),
            "unexpected Berlin ticket")
    for pack in sorted((game / "TicketPacks").glob("*/*.otp")):
        evaluate("0 (M.V.GetTicketName) 0 (M.V.GetTicketValue)", "--tickets", pack)
        counts["ticket_packs"] += 1

    for name in ("Grundorf", "Berlin-Spandau"):
        folder = game / "maps" / name
        result = run("map", folder, "--check-terrain").splitlines()
        grids = list(folder.glob("*.map.terrain"))
        require(grids and result[2] == f"{len(grids)} grids validated", f"terrain count in {name}")
        counts["terrain_grids"] += len(grids)
        for row in result[4:]:
            index, tx, tz, x, y, z, _ = row.split("\t", 6)
            result = run("map", folder, "--spawn", index)
            fields = dict(line.split("=",1) for line in result.splitlines() if "=" in line)
            expected = f"tile_{tx}_{tz}.map"
            require(fields["tile"] == expected, f"entry point tile differs for {name}")
            width = 300.0
            if name == "Berlin-Spandau":
                rad = 2 * math.atan(math.exp(int(tz)*math.tau/65536)) - math.pi/2
                width = struct.unpack("<f",struct.pack("<f",math.cos(rad)*40075016.69/65536))[0]
            require(abs(width-float(fields["width_m"])) < 1e-4, f"unexpected grid scale for {tz}")
            n,*heights = struct.unpack("<I3721f",(folder/(expected+".terrain")).read_bytes())
            require(n == 60, "unexpected terrain resolution")
            u,v = float(x)*n/width, float(z)*n/width
            i,j = min(int(u),59), min(int(v),59)
            a,b = u-i,v-j
            start = j*61+i
            # Barycentric weights for both terrain faces, evaluated directly on file bytes.
            elevation = (1-max(a,b))*heights[start] + min(a,b)*heights[start+62]
            elevation += max(a-b,0)*heights[start+1] + max(b-a,0)*heights[start+61]
            require(abs(float(fields["elevation_m"])-elevation) < .001, f"height differs for {name} {index}")
            require(abs(float(fields["clearance_m"])-(float(y)-elevation)) < .001,
                    f"clearance differs for {name} {index}")
            counts["spawn_points"] += 1
        probe = evaluate("0 0 0 (M.V.GetHeightAbovePoint)", "--map", folder, "--spawn", 0)
        require(abs(float(probe["number"])) < .001, f"unexpected ground clearance at {name} entry 0")
        data = game / "maps" / name / "TTData"
        require(data.is_dir(), f"Missing {data}")
        for path in sorted(data.glob("*.ttp")):
            fields = path.read_bytes().splitlines()
            stop_count = sum(field in (b"[station_typ2]", b"[station]") for field in fields)
            profiles = [i for i, field in enumerate(fields) if field == b"[profile]"]
            for profile, begin in enumerate(profiles):
                output = run("timetable", path, "--profile-index", profile)
                rows = [row.split("\t") for row in output.splitlines()[2:]]
                require(len(rows) == stop_count, f"station count mismatch in {path}")
                end = profiles[profile + 1] if profile + 1 < len(profiles) else len(fields)
                for i in range(begin, end):
                    if fields[i] not in (b"[profile_man_dep_time]", b"[profile_man_arr_time]"):
                        continue
                    column = 3 if fields[i] == b"[profile_man_dep_time]" else 2
                    actual = float(rows[int(fields[i + 1])][column])
                    expected = float(fields[i + 2]) * 60
                    require(math.isclose(actual, expected, abs_tol=.005), f"manual time mismatch in {path}:{i+1}")
                    counts["manual_stop_times"] += 1
                counts["trip_profiles"] += 1
                counts["stop_entries"] += stop_count

        for path in sorted(data.glob("*.ttl")):
            tour = -1
            trip = 0
            for field in path.read_bytes().splitlines():
                if field == b"[newtour]":
                    tour += 1
                    trip = 0
                elif field == b"[addtrip]":
                    if all_lines or (tour == 0 and trip == 0):
                        run("timetable", path, "--tour", tour, "--trip", trip)
                        counts["line_entries"] += 1
                    trip += 1
    print("Verified " + ", ".join(f"{v} {k.replace('_', ' ')}" for k, v in counts.items()))
    if notes:
        print(f"Native parser issued {len(notes)} distinct compatibility notes")
        for note in sorted(notes)[:4]:
            print(note)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", type=Path, default=os.getenv("OPENBUS_DIR"))
    parser.add_argument("--exe", type=Path, default=BASE / "build/omsi-core")
    parser.add_argument("--all-lines", action="store_true", help="open every stock scheduled departure")
    options = parser.parse_args()
    if not options.game_dir:
        sys.path.insert(0, str(BASE))
        from tools.omsi_profile import find_install
        options.game_dir = find_install().game
    test(options.game_dir.resolve(), options.exe.resolve(), options.all_lines)
