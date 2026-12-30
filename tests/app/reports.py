"""Desktop/CPU scene report parity, filters, protected destinations and transferred passengers."""
import csv
import json
from pathlib import Path

from outputs import protected_output


def test_reports(run, metrics, require, out: Path, game: Path, desktop: bool):
    info = list(csv.DictReader(run("--list-layers").splitlines(), delimiter="\t"))
    keys = [i["key"] for i in info]
    require(len(keys) == len(set(keys)) == 26 and {"terrain", "drivers", "player", "sky"} <= set(keys),
            "layer inventory")
    for bad in ("", ",terrain", "terrain,", "Tyres", "unknown"):
        run("--inspect-frame", "--hide", bad, status=1)
    run("--headless", "--hide", "sky", status=1)
    run("--inspect-frame", "--scene-report", out / "invalid.csv", status=1)
    run("--scene-report", game / "no-output.json", "--headless", status=1)
    invalid = out / "unrelated.json"
    original = b'{"schema": "foreign", "test": 42}\n'
    invalid.write_bytes(original)
    run("--inspect-frame", "--scene-report", invalid, status=1)
    run("--headless", "--scene-report", invalid, "--trace", invalid, status=1)
    require(invalid.read_bytes() == original, "unrelated diagnostics file replaced")

    def read(path, tick):
        raw = path.read_bytes()
        require(str(game).encode() not in raw, "content root leaked into report")
        require(protected_output(path), "scene report permissions")
        result = json.loads(raw)
        require(result["schema"] == "omsi-native-scene/v1" and result["tick"] == tick, "report header")
        require(len(result["tables"]) == 16, "scene inventory")
        for name, table in result["tables"].items():
            fields = table["columns"]
            require(len(set(fields)) == len(fields) and table["omitted"] == 0 and
                    all(len(r) == len(fields) for r in table["rows"]), "invalid field layout " + name)
        return result["tables"]

    opts = ["--time", "04:08:10", "--schedule", "none", "--frames", 20, "--camera", "cab", "--size", "800x480"]
    report = out / "scene.json"
    full = out / "full.omsi"
    filtered = out / "filtered.omsi"
    probe = metrics(run(*opts, "--headless", "--scene-report", report, "--save", full),
                    frame_check="passed", scene_tables=16, ticks=20, mirrors=1)
    tables = read(report, 20)
    wheels = tables["wheels"]["rows"]
    require([row[0] for row in wheels] == ["0 L", "0 R", "1 L", "1 R"]
            and all(row[1] in ("terrain", "road", "edge") and row[3] > 0 for row in wheels),
            "ordered wheel support and positive loads")
    objects = {row[0] for row in tables["objects"]["rows"]}
    labels = tables["labels"]["rows"]
    matches = {}
    for row in labels:
        matches.setdefault(row[0], []).append(row)
    require(len(matches) > 100 and len(labels) > len(matches), "distinct map strings and repeated labels")
    for name, group in matches.items():
        require(name and all(row[1] in objects and row[2] == i and row[4] == len(group)
                             for i, row in enumerate(group, 1)), "map label attribution")
    layer = {row[0]: row for row in tables["layers"]["rows"]}
    require(list(layer) == keys and all(r[1] and r[2] == r[3] for r in layer.values()), "unfiltered layer counts")
    require(len(tables["geometry"]["rows"]) == int(probe["draws"]), "geometry row count")
    require(layer["terrain"][2] == len(tables["tiles"]["rows"]) and layer["player"][3] > 20, "layer attribution")
    require([r[3] for r in tables["textures"]["rows"] if r[2] == "mirror"] == [":mirror/0"],
            "visible mirror texture keys")
    require(len(tables["services"]["rows"]) == 1 and len(tables["scripts"]["rows"]) > 100, "service and VM")
    metrics(run(*opts, "--headless", "--scene-report", report, "--save", filtered,
                "--hide", "player,terrain,sky,contacts", "--hide", "shadows"), mirrors=0, contact_shadows=0)
    require(full.read_bytes() == filtered.read_bytes(), "render filter changed driving journal")
    masked = read(report, 20)
    require(all(row[0] not in {"terrain", "player"} and row[-1] != "player" for row in masked["geometry"]["rows"]),
            "hidden parent or layer")
    require(not any(row[2] == "mirror" for row in masked["textures"]["rows"]), "dangling mirror")
    require(all(tables[k] == masked[k] for k in ("scripts", "services", "labels")),
            "filtered simulation state")
    if desktop:
        metrics(run(*opts, "--hidden", "--scene-report", report), scene_tables=16, ticks=20, missing_textures=0)
        gpu = read(report, 20)
        for name in tables.keys() - {"audio", "issues"}:
            require(tables[name] == gpu[name], "CPU/GPU scene report differs in " + name)
        require(dict(gpu["audio"]["rows"])["mixer"] == "connected" and dict(gpu["audio"]["rows"])["nodes"] > 0,
                "mixer stats")
        metrics(run(*opts, "--hidden", "--hide", "textures,sky,fog", "--no-audio"), mirrors=0, missing_textures=0)
    print("Frame reports, layer provenance, simulation isolation and protected destinations passed", flush=True)

    noon = ["--time", "12:08:10"]
    assignments = list(csv.DictReader(run(*noon, "--list-duties").splitlines(), delimiter="\t"))
    service = next(d["id"] for d in assignments if d["line"] == "76" and d["stop"] == "2")
    load = [*noon, "--take-duty", service, "--estimate-load", "--collisions"]
    run("--estimate-load", status=1)
    metrics(run(*load, "--headless", "--scene-report", report, "--frames", 1),
            onboard=3, boarded=0, alighted=0, initial_load=3, estimated_load=1)
    result = read(report, 1)
    riders = [r for r in result["people"]["rows"] if r[0] == "passenger"]
    require(len(riders) == 3 and len({r[7] for r in riders if r[2] == "seated"}) == 3, "restored seats")
    half, resumed, direct = (out / (name + ".omsi") for name in ("take", "finish", "all"))
    run(*load, "--autodrive", "--headless", "--frames", 500, "--save", half)
    run("--resume", half, "--headless", "--frames", 1000, "--save", resumed)
    run(*load, "--autodrive", "--headless", "--frames", 1500, "--save", direct)
    require(direct.read_bytes() == resumed.read_bytes(), "estimated journey mismatch")
    require("@load 3\n" in half.read_text(), "estimate persistence")
    half.write_text(half.read_text().replace("@load 3\n", "@load 1\n"))
    run("--resume", half, "--headless", status=1)
    book = out / "load.logbook"
    completed = metrics(run(*load, "--verify-trip", "--logbook", book, "--stop-report"),
                        initial_load=3, expected_stops=6, served=6, trip_verification="passed", onboard=0)
    require(int(completed["boarded"]) + 3 == int(completed["alighted"]), "passenger balance")
    metrics(run("--inspect-driver", "--logbook", book), native_stops=6, native_boarded=completed["boarded"],
            native_completed=1)
    print("Estimated riders, seats, service completion, journey ownership and replay passed", flush=True)
