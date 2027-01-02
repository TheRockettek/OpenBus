"""Exercise the batch exporter with installed-style synthetic maps."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def exercise(root):
    script = Path(__file__).resolve().parents[2] / "tools/export_vectors.py"
    game, output = root / "installation", root / "output"
    for directory in ("Vehicles", "Splines", "Scenery"):
        (game / directory).mkdir(parents=True)
    (game / "Splines/road.sli").write_text("[path]\n0\n1\n0\n2.7\n0\n", encoding="ascii")
    (game / "Scenery/tree.sco").write_text("[tree]\n", encoding="ascii")
    names = ["A Town", "Höhen"]
    for name in names:
        folder = game / "Maps" / name
        folder.mkdir(parents=True)
        (folder / "global.cfg").write_text("[map]\n0\n0\nroad.map\n", encoding="ascii")
        (folder / "road.map.terrain").write_bytes(struct.pack("<I", 60) + bytes(61*61*4))
        (folder / "road.map").write_text(
            "[version]\n14\n[terrain]\n"
            "[spline]\n0\nSplines\\road.sli\n41\n0\n0\n10\n0\n0\n0\n60\n0\n0\n0\n0\n0\n0\n0\n0\n\n"
            "[splineAttachement]\n0\nScenery\\tree.sco\n15\n0\n1\n0.2\n2\n0\n0\n0\n1\n200000\n1\n0\n",
            encoding="ascii")

    def batch(destination, expected, *extra):
        result = subprocess.run([sys.executable, script, "--binary", sys.argv[1],
                                 "--game-dir", game, "--output", destination, *extra],
                                capture_output=True, timeout=30)
        if result.returncode != expected:
            raise RuntimeError(result.stdout, result.stderr)

    batch(output, 0)
    files = [output / (name + ".json") for name in names]
    layers = [json.loads(path.read_text(encoding="utf-8")) for path in files]
    if [layer["name"] for layer in layers] != names:
        raise RuntimeError("map directory names lost")
    if len({layer["mapId"] for layer in layers}) != 2 or not all(layer["roads"] for layer in layers):
        raise RuntimeError("missing or duplicate vector layers")
    files[0].write_bytes(b"unrelated")
    batch(output, 1, "--jobs", "1", "--map-revision", "new")
    if files[0].read_bytes() != b"unrelated" or layers[1]["mapId"] == json.loads(
            files[1].read_text(encoding="utf-8"))["mapId"]:
        raise RuntimeError("failed export overwrote unrelated data or blocked a later map")
    batch(game / "protected", 2)
    if (game / "protected").exists():
        raise RuntimeError("created output in the installation")
    (game / "Maps" / names[0] / "road.map").write_text("[version]\n14\n[terrain]\n", encoding="ascii")
    batch(root / "empty-roads", 1)
    empty = root / "empty-roads" / (names[0] + ".json")
    if json.loads(empty.read_text(encoding="utf-8"))["roads"]:
        raise RuntimeError("empty map unexpectedly had roads")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="openbus-vectors-") as temporary:
        exercise(Path(temporary))
