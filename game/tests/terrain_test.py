#!/usr/bin/env python3
"""Exercise the native terrain reader without a game installation."""

import math
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

EXE = Path(sys.argv.pop(1)).resolve() if len(sys.argv) > 1 else Path("build/omsi-core").resolve()


class Terrain(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.folder = self.root / "Map"
        self.folder.mkdir()
        self.cfg = self.folder / "global.cfg"
        self.text = ("[name]\nTest\n[description]\n[map]\nnot a tile\n[end]\n"
                     "[entrypoints]\n1\n5\n106\n0\n2.5\n10\n2.5\n0\n1\n0\n0\n0\nJörg\n"
                     "[map]\n-1\n0\nTest.map\n[map]\n2\n1\nAbsent.map\n")
        self.cfg.write_text(self.text, encoding="utf-16")
        self.grid = self.folder / "test.MAP.terrain"
        samples = [0.0] * 3721
        samples[1], samples[61], samples[62] = 5, 10, 30
        samples[-1] = 40
        self.grid.write_bytes(struct.pack("<I3721f", 60, *samples))

    def invoke(self, *args, error=None):
        run = subprocess.run([EXE, *map(str, args)], timeout=10, text=True, encoding="utf-8", capture_output=True)
        if error:
            self.assertNotEqual(run.returncode, 0)
            self.assertIn(error, run.stderr)
        else:
            self.assertEqual(run.returncode, 0, run.stderr)
        return run.stdout

    def point(self, x, z, error=None):
        output = self.invoke("map", self.folder, "--tile", -1, 0, "--point", x, z, error=error)
        return dict(line.split("=", 1) for line in output.splitlines() if "=" in line)

    def test_triangles_and_bounds(self):
        # Two asymmetric faces distinguish a transposed grid or a bilinear sampler.
        for x, z, height in [(0,0,0), (5,0,5), (0,5,10), (5,5,30), (2.5,2.5,15),
                             (4,1,9), (1,4,12), (300,300,40)]:
            point = self.point(x,z)
            self.assertAlmostEqual(float(point["elevation_m"]), height, places=5)
            normal = list(map(float, point["normal"].split()))
            self.assertAlmostEqual(math.hypot(*normal), 1, places=6)
            self.assertGreater(normal[1], 0)
        self.point(-1, 0, "outside terrain")
        self.point(0, 300.1, "outside terrain")
        self.point(0, "nan", "expected a number")

    def test_map_and_spawn(self):
        result = self.invoke("map", self.cfg, "--check-terrain")
        self.assertIn("2 tiles, 1 terrain files, 1 missing, 1 entry points", result)
        self.assertIn("Jörg", result)
        self.assertIn("clearance_m=-5", self.invoke("map", self.cfg, "--spawn", 0))
        self.invoke("map", self.cfg, "--tile", 2, 1, error="missing terrain")
        self.invoke("map", self.cfg, "--tile", 3, 1, error="unknown map tile")
        self.invoke("map", self.cfg, "--spawn", 1, error="unknown map entry")
        self.invoke("map", self.cfg, "--point", 1, 2, error="--tile")
        self.invoke("map", self.cfg, "--spawn", 0, "--tile", -1, 0, error="--spawn")

    def test_quaternion_callback(self):
        # Rotation (0,1,0,0) turns +X into -X. At (0,2.5), h=5.
        cmd = ["--map", self.cfg, "--spawn", 0, "--strict"]
        for expression, value in [("2.5 0 0", 5), ("2.5 0 1", 6), ("2.5 0 2", 1024)]:
            result = self.invoke("eval", expression + " (M.V.GetHeightAbovePoint)", *cmd)
            self.assertEqual(result.splitlines()[0], f"number={value}")
        self.invoke("eval", "4 0 0 (M.V.GetHeightAbovePoint)", *cmd, error="outside terrain")

    def test_world_grid(self):
        self.cfg.write_text("[worldcoordinates]\n" + self.text, encoding="cp1252")
        self.assertAlmostEqual(float(self.point(0,0)["width_m"]), 40075016.69 / 65536, places=4)

    def test_malformed_grids(self):
        original = self.grid.read_bytes()
        for data in [b"", original[1:], original + b"?", struct.pack("<I", 61) + original[4:]]:
            self.grid.write_bytes(data)
            self.invoke("map", self.cfg, "--check-terrain", error="expected 60")
        self.grid.write_bytes(original[:4] + struct.pack("<f", float("nan")) + original[8:])
        self.invoke("map", self.cfg, "--check-terrain", error="invalid elevation")

    def test_reject_unsafe_paths_and_duplicate_tiles(self):
        self.cfg.write_text("[map]\n0\n0\n../outside.map\n")
        self.invoke("map", self.cfg, error="expected a data filename")
        self.cfg.write_text(self.text + "[map]\n-1\n0\nsecond.map\n")
        self.invoke("map", self.cfg, error="duplicate map tile")
        first = self.invoke("map", self.cfg, "--first-tile", "--tile", "-1", "0")
        self.assertIn("3 tiles", first)
        self.assertIn("1 duplicate tile declarations", first)
        self.assertIn("tile=Test.map", first)
        self.cfg.write_text(self.text)
        outside = self.root / "outside"
        self.grid.rename(outside)
        try:
            self.grid.symlink_to(outside)
        except OSError as error:
            if os.name != "nt" or getattr(error, "winerror", None) not in (1, 5, 50, 120, 1314):
                raise
            print("Skipped unavailable symbolic link fixture:", error)
        else:
            self.invoke("map", self.cfg, error="leaves its directory")
            self.grid.unlink()
            local = self.folder / "local.terrain"
            outside.rename(local)
            self.grid.symlink_to(local)
            result = self.invoke("map", self.cfg, "--check-terrain")
            self.assertIn("2 tiles, 1 terrain files, 1 missing", result)


if __name__ == "__main__":
    unittest.main()
