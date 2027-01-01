"""Small synthetic Steam library, no account or game files required."""

import errno
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from tools.omsi_profile import (command, driver_view, environment, find_install, find_situation, first_options,
                                material_floats, prepare, situation_files)


# Include signed integers, exponents, decimal fractions and non-material indices.
X = (b"xof 0303txt 0032\r\nMesh Example {\n3;\n"
     b"Material paint { 1;0.5;0;1;;\n-2;\n1e3;2E-2;.25;;\n0.00;+1;3;;\n"
     b'TextureFilename { "test.bmp"; }\n}\n}')
ADAPTED = (b"xof 0303txt 0032\r\nMesh Example {\n3;\n"
           b"Material paint { 1.0;0.5;0.0;1.0;;\n-2.0;\n1e3;2E-2;.25;;\n0.00;+1.0;3.0;;\n"
           b'TextureFilename { "test.bmp"; }\n}\n}')


class Profile(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.steam = self.base / "steam"
        self.profile = self.base / "test profile"
        library = self.base / "second library"
        self.common = library / "steamapps/common"
        self.game = self.common / "OMSI 2"
        (self.steam / "steamapps").mkdir(parents=True)
        (self.steam / "steamapps/libraryfolders.vdf").write_text(f'"path"\t"{library}"\n')
        for name in ["Proton - Experimental/proton", "SteamLinuxRuntime_test/run"]:
            p = self.common / name
            p.parent.mkdir(parents=True)
            p.touch(mode=0o755)
        (self.common / "Proton - Experimental/toolmanifest.vdf").write_text('"require_tool_appid" "5678"')
        (library / "steamapps/appmanifest_5678.acf").write_text('"installdir" "SteamLinuxRuntime_test"')
        for name in ("Omsi.exe", "steam_api.dll", "helper/path.sli", "maps/Grundorf/global.cfg",
                     "maps/Grundorf/laststn.osn", "maps/Grundorf/laststn.osn.owt", "Drivers/player.odr",
                     "Vehicles/Example/example.bus", "Sceneryobjects/Sign/image.png",
                     "Sceneryobjects/Street/original.x", "plugins/example.dll", "options.cfg"):
            f = self.game / name
            f.parent.mkdir(parents=True, exist_ok=True)
            f.write_bytes(b"original")
        self.mesh = Path("Sceneryobjects/Sign/test.X")
        (self.game / self.mesh).write_bytes(X)
        with patch.dict(os.environ, {"OPENBUS_DIR": ""}):
            self.install = find_install(self.steam)

    def test_content_environment(self):
        with patch.dict(os.environ, {"OPENBUS_DIR": str(self.game)}):
            self.assertEqual(find_install(self.steam).game, self.game)

    def test_material_conversion(self):
        self.assertEqual(material_floats(X), ADAPTED)
        self.assertEqual(material_floats(ADAPTED), ADAPTED)
        binary = X.replace(b"txt ", b"bin ")
        self.assertEqual(material_floats(binary), binary)
        self.assertEqual(material_floats(X[:50]), X[:50])

    def test_new_options(self):
        for nl in [b"\n", b"\r\n"]:
            data = nl.join([b"[last_map]", b"other", b"[name]", b"J\xf6rg", b""])
            new = first_options(data)
            self.assertIn(b"[last_map]" + nl + b"maps\\Grundorf\\global.cfg", new)
            self.assertIn(b"J\xf6rg", new)
            self.assertEqual(new, first_options(new))
            self.assertEqual(new.count(b"[sound_noreverb]"), 1)

    def test_launch(self):
        self.assertEqual(self.install.game, self.game)
        argv = command(self.install, self.profile)
        self.assertEqual(argv[0], str(self.common / "SteamLinuxRuntime_test/run"))
        self.assertEqual(argv[-2:], [str(self.profile / "game/Omsi.exe"), "-windowed"])
        for dxvk in (False, True):
            env = environment(self.install, self.profile, dxvk)
            self.assertEqual(env["WINEPREFIX"], str(self.profile / "compat/pfx"))
            self.assertEqual(env["PROTON_USE_WINED3D"], "0" if dxvk else "1")
            self.assertEqual(env["SteamAppId"], "252530")
        self.assertFalse(self.profile.exists())

    def test_profile(self):
        state = prepare(self.install, self.profile)
        self.assertEqual(state["adjusted"], [str(self.mesh)])
        dest = self.profile / "game"
        self.assertEqual((dest / self.mesh).read_bytes(), ADAPTED)
        self.assertEqual((self.game / self.mesh).read_bytes(), X)
        self.assertFalse(any(f.is_symlink() for f in dest.rglob("*")))
        self.assertTrue((dest / "Sceneryobjects/Sign/image.png").is_file())
        self.assertFalse((dest / "plugins/example.dll").exists())
        self.assertTrue((dest / "Vehicles").is_dir())
        saves = ("options.cfg", "Drivers/player.odr", "maps/Grundorf/laststn.osn",
                 "Vehicles/Example/example.bus", "Sceneryobjects/Sign/image.png", "maps/Grundorf/global.cfg",
                 "maps/Grundorf/laststn.osn.owt")
        for name in saves:
            (dest / name).write_bytes(b"private")
            self.assertEqual((self.game / name).read_bytes(), b"original")
        self.assertEqual(prepare(self.install, self.profile), state)
        for name in saves:
            self.assertEqual((dest / name).read_bytes(), b"private")
        self.assertEqual(json.loads((self.profile / "omsi-profile.json").read_text()), state)

    def test_fallback_copy_is_private(self):
        with patch("tools.omsi_profile.fcntl.ioctl", side_effect=OSError(errno.EOPNOTSUPP, "no reflinks")):
            state = prepare(self.install, self.profile)
        self.assertEqual(state["cloned"], 0)
        self.assertGreater(state["copied_bytes"], 0)
        self.assertGreater(state["copied"], 10)
        for original in (self.game / "maps").rglob("*"):
            if original.is_file():
                private = self.profile / "game" / original.relative_to(self.game)
                self.assertFalse(original.samefile(private))
                private.write_bytes(b"cache")
                self.assertEqual(original.read_bytes(), b"original")

    def test_reject_links_atomically(self):
        linked = self.game / "Sceneryobjects/linked"
        for original in (self.game / "maps", self.game / "options.cfg"):
            linked.symlink_to(original)
            with self.assertRaises(ValueError):
                prepare(self.install, self.profile)
            self.assertFalse(self.profile.exists())
            self.assertFalse(list(self.base.glob(".omsi-new-*")))
            linked.unlink()

    def test_copy_space_check(self):
        with patch("tools.omsi_profile.fcntl.ioctl", side_effect=OSError(errno.EXDEV, "cross-device")), \
             patch("tools.omsi_profile.shutil.disk_usage") as usage:
            usage.return_value.free = 2
            with self.assertRaisesRegex(ValueError, "lacks space"):
                prepare(self.install, self.profile)
            self.assertFalse(self.profile.exists())
            self.assertFalse(list(self.base.glob(".omsi-new-*")))

    def test_opt_out(self):
        state = prepare(self.install, self.profile, False)
        self.assertFalse(state["adjusted"])
        self.assertEqual((self.profile / "game" / self.mesh).read_bytes(), X)
        with self.assertRaises(ValueError):
            prepare(self.install, self.profile, True)

    def test_no_clobber(self):
        for target in [self.base, self.game, self.game / "subfolder", self.steam]:
            with self.assertRaises(ValueError):
                prepare(self.install, target)
        self.assertFalse((self.game / "subfolder").exists())
        prepare(self.install, self.profile)
        (self.profile / "game/Omsi.exe").write_text("different")
        with self.assertRaises(ValueError):
            prepare(self.install, self.profile)
        self.assertEqual((self.game / "Omsi.exe").read_text(), "original")

    def test_detect_update(self):
        prepare(self.install, self.profile)
        (self.game / "Omsi.exe").write_text("update")
        with self.assertRaises(ValueError):
            prepare(self.install, self.profile)
        self.assertEqual((self.profile / "game/Omsi.exe").read_text(), "original")

    def test_situation(self):
        path = self.game / "Situations/Daytime.osn"
        path.parent.mkdir()
        path.write_bytes("[map]\r\nmaps\\Demo\\global.cfg\r\n".encode("utf-16"))
        weather = path.with_suffix(".osn.owt")
        weather.write_bytes(b"weather")
        folder = self.game / "maps/Demo"
        folder.mkdir()
        (folder / "global.cfg").touch()
        (folder / "laststn.osn").write_bytes(b"old save")
        (folder / "laststn.osn.owt").write_bytes(b"old weather")
        self.assertEqual(situation_files(self.game), [path])
        situation = find_situation(self.game, "daytime")
        self.assertEqual(situation, find_situation(self.game, path.name))
        prepare(self.install, self.profile, situation=situation)
        dest = self.profile / "game"
        self.assertIn(b"maps\\Demo\\global.cfg", (dest / "options.cfg").read_bytes())
        save = dest / "maps/Demo/laststn.osn"
        self.assertEqual(save.read_bytes(), path.read_bytes())
        self.assertEqual((dest / "maps/Demo/laststn.osn.owt").read_bytes(), b"weather")
        self.assertEqual((folder / "laststn.osn.owt").read_bytes(), b"old weather")
        save.write_bytes(b"new progress")
        prepare(self.install, self.profile, situation=situation)
        self.assertEqual(save.read_bytes(), b"new progress")
        self.assertEqual((folder / "laststn.osn").read_bytes(), b"old save")
        with self.assertRaises(ValueError):
            prepare(self.install, self.profile)

    def test_cab_view_preserves_other_bytes(self):
        for encoding in ['utf-16', 'utf-8-sig', 'cp1252']:
            data = "[vehicle]\r\nJörg\r\n[view]\r\n3\r\n"
            self.assertEqual(driver_view(data.encode(encoding)), data.replace('3', '0').encode(encoding))
        for data in [b'[view]\n3\n', b'[vehicle]\n[view]\n36\n', b'[vehicle]\n[view]\n0']:
            self.assertEqual(driver_view(data), data)

    def test_invalid_situation(self):
        with self.assertRaises(ValueError):
            find_situation(self.game, "../options.cfg")
        path = self.game / "Situations/Invalid.osn"
        path.parent.mkdir()
        path.write_bytes(b"[map]\nmaps\\..\\global.cfg\n")
        with self.assertRaises(ValueError):
            find_situation(self.game, "Invalid")
        path.with_suffix(".osn.owt").touch()
        with self.assertRaises(ValueError):
            find_situation(self.game, "Invalid")


if __name__ == "__main__":
    unittest.main()
