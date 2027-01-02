"""Export multiplayer vectors for every map listed by OpenBus."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
import os
from pathlib import Path
import re
import subprocess
import sys


BUILD = Path(__file__).resolve().parents[1] / "build"
SUMMARY = re.compile(r"^map_id=([0-9a-f]+) routes=(\d+) skipped=(\d+)$", re.MULTILINE)


def find_binary():
    name = "omsi-native.exe" if os.name == "nt" else "omsi-native"
    presets = ("windows-clang-headless", "windows-clang-desktop", "windows-headless",
               "windows-desktop", "dev-headless", "dev-desktop", "headless", "")
    return next((BUILD / p / name for p in presets if (BUILD / p / name).is_file()), None)


def run(command):
    return subprocess.run(command, capture_output=True, text=True, encoding="utf-8",
                          errors="replace", check=False)


def export(command, folder, name):
    # Keep overwrite checks and atomic publication in the native exporter.
    result = run([*command, "--map", name, "--export-map", str(folder / (name + ".json"))])
    summary = SUMMARY.search(result.stdout)
    if result.returncode or not summary:
        return "FAILED", result.stderr.strip() or f"missing summary (exit {result.returncode})"
    # Read one layer per worker. Report empty maps even if OpenBus had
    # no available tiles to attempt and therefore reported zero skips.
    with (folder / (name + ".json")).open(encoding="utf-8") as source:
        layer = json.load(source)
    if (not isinstance(layer, dict) or layer.get("format") != "openbus-vectors-1"
            or layer.get("mapId") != summary[1] or not isinstance(layer.get("roads"), list)
            or not isinstance(layer.get("routes"), list) or len(layer["routes"]) != int(summary[2])):
        return "FAILED", "unexpected vector data"
    roads = len(layer["roads"])
    detail = f"{summary[0]} roads={roads}"
    if not roads:
        detail += " (no road geometry)"
    if int(summary[3]):
        detail += "\n" + result.stderr.strip()
    return ("PARTIAL" if not roads or int(summary[3]) else "OK"), detail


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=find_binary(),
                        help="path to a built omsi-native executable")
    parser.add_argument("--game-dir", type=Path, help="OMSI installation (default: OpenBus discovery)")
    parser.add_argument("--output", type=Path, default=BUILD / "vectors",
                        help="output folder (default: game/build/vectors)")
    parser.add_argument("--map-revision", help="same revision label used by joining drivers")
    parser.add_argument("--jobs", type=int, default=2, help="simultaneous map exports (default: 2)")
    args = parser.parse_args(argv)
    if not args.binary or not args.binary.is_file():
        parser.error("build omsi-native first or specify --binary PATH")
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    command = [str(args.binary.resolve()), "--headless"]
    if args.game_dir:
        command.extend(["--game-dir", str(args.game_dir.resolve())])
    if args.map_revision:
        command.extend(["--map-revision", args.map_revision])
    try:
        listing = run([*command, "--list-maps"])
        if listing.returncode:
            parser.error(listing.stderr.strip() or "could not list maps")
        names = listing.stdout.splitlines()
        if not names:
            parser.error("no installed maps found")
        if any(not n or n in (".", "..") or Path(n).name != n for n in names):
            parser.error("unexpected map name in --list-maps output")
        folder = args.output.resolve()
        root = args.game_dir or os.environ.get("OPENBUS_DIR")
        if (root and folder.is_relative_to(Path(root).resolve())) or any(
                (p / "Vehicles").is_dir() and (p / "maps").is_dir()
                for p in (folder, *folder.parents)):
            parser.error("output must be outside the OMSI installation")
        folder.mkdir(parents=True, exist_ok=True)
    except OSError as exc:
        parser.error(str(exc))

    print(f"Exporting {len(names)} maps to {folder}", flush=True)
    counts = {"OK": 0, "PARTIAL": 0, "FAILED": 0}
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        tasks = {pool.submit(export, command, folder, name): name for name in names}
        for i, task in enumerate(as_completed(tasks), 1):
            try:
                status, detail = task.result()
            except (OSError, ValueError) as exc:
                status, detail = "FAILED", str(exc)
            counts[status] += 1
            print(f"[{i}/{len(names)}] {status} {tasks[task]}  {detail}", flush=True)
    print(f"{counts['OK']} complete, {counts['PARTIAL']} partial, {counts['FAILED']} failed")
    return int(counts["OK"] != len(names))


if __name__ == "__main__":
    sys.exit(main())
