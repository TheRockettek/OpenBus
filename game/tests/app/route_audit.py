"""Exercise the public audit CLI against a tiny local map, without game files."""
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def exercise(directory):
    game = directory / "Nächste Haltestelle"
    folder = game / "Maps" / "Test"
    folder.mkdir(parents=True)
    vehicles = game / "Vehicles"
    vehicles.mkdir()
    for name in ("test.bus", "test.osc"):
        shutil.copyfile(Path(__file__).parents[1] / "vehicle" / name, vehicles / name)
    with (vehicles / "test.bus").open("a", encoding="ascii") as config:
        config.write("\n[model]\nmodel.cfg\n")
    (vehicles / "model.cfg").write_text("Headless test model\n", encoding="ascii")
    (folder / "tile.map").write_text("[version]\n14\n[terrain]\n", encoding="ascii")
    (folder / "global.cfg").write_text(
        "[map]\n0\n0\ntile.map\n[entrypoints]\n1\n-1\n0\n0\n100\n1\n100\n0\n0\n0\n1\n0\nStart\n",
        encoding="ascii",
    )
    drive = directory / "still.drive"
    drive.write_text("0 brake 1\n", encoding="ascii")
    audit = directory / "höhen.json"
    trace = directory / "audit.csv"
    control = directory / "control.csv"

    def run(*args, status=0):
        result = subprocess.run(
            [sys.argv[1], "--game-dir", game, "--map", "Test", "--bus", "test.bus",
             "--schedule", "none", "--hof", "none", "--tickets", "none", "--range", "80",
             "--frames", "12", "--drive", drive, *args],
            capture_output=True, timeout=30,
        )
        require(result.returncode == status, (result.returncode, result.stdout, result.stderr))

    def surface(slope):
        # A deliberately excessive crossfall centred on the spawn point.
        heights = [1 + (col - 20) * 5 * slope for _ in range(61) for col in range(61)]
        (folder / "tile.map.terrain").write_bytes(struct.pack("<I3721f", 60, *heights))

    surface(0)
    run("--headless", "--trace", control)
    run("--route-audit", audit, "--trace", trace)
    require(control.read_bytes() == trace.read_bytes(), "observation changed simulation")
    flat = json.loads(audit.read_text(encoding="utf-8"))
    require(flat["schema"] == "openbus-route-audit/v1" and flat["ticks"] == 12
            and flat["wheel_samples"] == flat["terrain_samples"] == 48
            and flat["end_reason"] == "frame_limit" and not flat["visits"]
            and flat["road_samples"] == flat["edge_samples"] == 0
            and not flat["tyre_response"] and not flat["suspension_response"] and not flat["passenger_balance"]
            and not flat["junction_grades"] and not flat["auto_clearance"] and not flat["body_checks"]
            and flat["bus"] == "Vehicles/test.bus" and flat["map"] == "Test"
            and not flat["events"] and not flat["guide_issues"], flat)
    run("--route-audit", audit, "--tyre-response", "40", "--suspension-response", "75",
        "--passenger-balance", "60", "--junction-grades", "--auto-clearance")
    options = json.loads(audit.read_text(encoding="utf-8"))
    require(options["tyre_response"] == 40 and options["suspension_response"] == 75
            and options["passenger_balance"] == 60 and options["junction_grades"]
            and options["auto_clearance"] and options["body_checks"], options)
    surface(.35)
    run("--route-audit", audit)
    tilted = json.loads(audit.read_text(encoding="utf-8"))
    splits = [e for e in tilted["events"] if e["kind"] == "right_minus_left_m"]
    require(len(splits) == 2 and {e["wheel"] for e in splits} == {1, 3}
            and all(e["first"] == 1 and e["last"] == 12 and e["peak"] == 1
                    and e["tile"]["index"] == e["tile"]["x"] == e["tile"]["z"] == 0
                    and e["tile"]["local_x"] == e["x"] and e["tile"]["local_z"] == e["z"]
                    and e["value"] > .45 and e["source"] == "terrain" for e in splits),
            tilted)
    first = audit.read_bytes()
    run("--route-audit", audit)
    require(first == audit.read_bytes(), "audit is not deterministic")
    audit.write_text("unrelated\n", encoding="ascii")
    run("--route-audit", audit, status=1)
    run("--route-audit", audit, "--trace", audit, status=1)
    run("--route-audit", game / "protected.json", status=1)
    require(audit.read_bytes().strip() == b"unrelated" and not (game / "protected.json").exists(),
            "audit replaced unrelated data")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="openbus-route-") as temporary:
        exercise(Path(temporary))
