#!/usr/bin/env python3
"""Run every controllable local bus through a complete native Grundorf service."""

import argparse
import collections
import csv
from pathlib import Path
import re
import subprocess
import sys


METRICS = (
    "ticks", "served", "calls", "boarded", "alighted", "onboard", "capacity",
    "tickets_sold", "stamped", "passes", "fare_pending", "fare_mistakes",
    "distance_m", "peak_kmh", "gear", "parking", "parked", "engine_on", "traction_ready",
    "door_count", "door_front", "door_rear", "moving_open", "contact_ticks", "impacts",
    "missing_surface_ticks", "unhandled", "electrical_fault", "engine_fault", "transmission_fault",
    "door_fault", "red_entries", "overspeed_events", "vehicle_sections", "terminal",
)
COLUMNS = ("status", "bus", "driver", *METRICS, "detail")
VALUE = re.compile(r"(?:^|\s)([a-z_]+)=([^\s]+)")


def buses(source):
    # Each family gets its first test before we spend time on all its variants.
    families = {}
    seen = set()
    for row in csv.reader(source, delimiter="\t", quoting=csv.QUOTE_NONE):
        if len(row) < 2 or row[0] not in {"controlled", "single-door"} or row[1] in seen:
            continue
        path = Path(row[1])
        if len(path.parts) != 3 or path.parts[0] != "Vehicles" or ".." in path.parts or path.suffix.lower() != ".bus":
            raise ValueError(f"Expected a relative Vehicles/folder/file.bus path, received {path}")
        families.setdefault(path.parent, collections.deque()).append(str(path))
        seen.add(row[1])
    while any(families.values()):
        for group in families.values():
            if group:
                yield group.popleft()


def classify(returncode, output):
    metrics = dict(VALUE.findall(output))
    result = {k: metrics.get(k, "") for k in METRICS}
    status = re.search(r"^driver=(.*?) completed=", output, flags=re.MULTILINE)
    result["driver"] = status[1] if status else ""
    detail = next((line for line in output.splitlines()
                   if line.startswith(("No movement", "Error:", "error:", "Unable to"))), "")
    verified = metrics.get("trip_verification") == "passed"
    if returncode == 0 and verified:
        accounting = (metrics.get("boarded") == metrics.get("alighted") and
                      metrics.get("onboard") == metrics.get("fare_pending") == "0")
        if not accounting:
            state = "accounting"
        elif metrics.get("calls") != "8" or metrics.get("served") != "8":
            state = "calls"
        elif any(metrics.get(k) != "0" for k in ("contact_ticks", "moving_open", "fare_mistakes",
                                                 "missing_surface_ticks", "unhandled", "red_entries")):
            state = "inspect"
        else:
            state = "passed"
    elif returncode == 2 and not verified:
        state = "incomplete"
    else:
        state = "error"
        if not detail:
            detail = output.strip().splitlines()[-1] if output.strip() else f"host returned {returncode}"
    result.update(status=state, detail=detail.replace("\t", " ")[:250])
    return result


def run(args, path):
    command = [str(args.host.resolve()), "--game-dir", str(args.game_dir.resolve()), "--bus", path,
               "--verify-trip", "--stop-report", "--collisions", "--match-trip", "--no-map-demand"]
    if not args.traffic:
        command.append("--no-traffic")
    if args.manual:
        command.append("--manual")
    try:
        probe = subprocess.run(command, text=True, encoding="utf-8", errors="replace", timeout=args.timeout,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False)
    except subprocess.TimeoutExpired:
        return {"status": "timeout", "bus": path, "detail": f"over {args.timeout:g} s"}
    return {"bus": path, **classify(probe.returncode, probe.stdout)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", type=Path, help="built omsi-native executable")
    parser.add_argument("game_dir", type=Path, help="local installation root")
    parser.add_argument("fleet", type=Path, help="tab-separated vehicle-fleet output")
    parser.add_argument("--traffic", action="store_true", help="also run moving AI traffic")
    parser.add_argument("--manual", action="store_true", help="request manual gear control for selected buses")
    parser.add_argument("--match", action="append", default=[], help="case-insensitive filename substring")
    parser.add_argument("--timeout", type=float, default=180, help="wall-clock limit per service, default 180 seconds")
    args = parser.parse_args()
    if not args.host.is_file() or not args.game_dir.is_dir() or not 0 < args.timeout <= 3600:
        parser.error("check the host, game directory and timeout")
    with args.fleet.open(encoding="utf-8", newline="") as source:
        paths = [p for p in buses(source)
                 if not args.match or any(m.casefold() in p.casefold() for m in args.match)]
    if not paths:
        parser.error("no controlled or single-door definitions selected")
    report = csv.DictWriter(sys.stdout, fieldnames=COLUMNS, delimiter="\t", lineterminator="\n")
    report.writeheader()
    counts = collections.Counter()
    for number, path in enumerate(paths, 1):
        result = run(args, path)
        counts[result["status"]] += 1
        report.writerow(result)
        sys.stdout.flush()
        if result["status"] != "passed":
            print(f"{number}/{len(paths)} {path} {result['status']} {result.get('driver','')} {result['detail']}",
                  file=sys.stderr, flush=True)
    print(f"vehicles={len(paths)}", *(f"{k}={v}" for k, v in sorted(counts.items())), file=sys.stderr)
    return 0 if counts["passed"] == len(paths) else 1


if __name__ == "__main__":
    raise SystemExit(main())
