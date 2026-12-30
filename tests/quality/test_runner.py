"""Regression checks for the quality runner itself, including optimized Python."""
import argparse
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import run
import mutation_runner
from view_cases import view_cases


class RunnerTests(unittest.TestCase):
    def test_manifest_encoding_independent_of_locale(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "data.json"
            path.write_bytes('{"args": ["Aä🚌"]}'.encode("utf-8"))
            # Simulate a Windows non-UTF-8 default even on UTF-8 hosts.
            original = Path.read_text
            def read_text(file, encoding=None, **kwargs):
                return original(file, encoding=encoding or "cp1252", **kwargs)
            with patch.object(Path, "read_text", read_text):
                self.assertEqual(run.read_json(path), {"args": ["Aä🚌"]})

    def test_reference_flags_preserve_older_binary_workloads(self):
        self.assertEqual(run.reference_render_flags("--range METRES"), ["--range", "500"])
        self.assertEqual(run.reference_render_flags("--range --mirror-interval --mirror-fps --no-stagger-mirrors"),
                         ["--range", "500", "--mirror-interval", "1", "--mirror-fps", "0", "--no-stagger-mirrors"])
        self.assertEqual(run.reference_render_flags("--range --player-script-hz"),
                         ["--range", "500", "--player-script-hz", "50"])

    def test_provider_diagnostics_and_heap_exhaustion(self):
        summary = "visible=3 culled=5 draw_calls=7 triangles=9 mirrors=1 mirror_triangles=4\n"
        reference = run.graphics_details("OpenGL Mesa\n" + summary)
        current = run.graphics_details("Diligent Vulkan 1.4 | Mesa\n" + summary)
        self.assertNotEqual(reference["device"], current["device"])
        self.assertEqual(reference["workload"], current["workload"])
        self.assertEqual(current["workload"]["mirror_triangles"], 4)
        for error in ("error: GPU device lost", "warning: Space in dynamic heap is almost exhausted"):
            with self.assertRaises(RuntimeError):
                run.graphics_details("Diligent Vulkan 1.4 | Mesa\n" + summary + "Diligent " + error)

    def test_map_optimization_flags(self):
        self.assertEqual(run.map_optimization_flags("off"), [])
        cpu = run.map_optimization_flags("cpu")
        self.assertEqual(len(set(cpu)), 7)
        self.assertNotIn("--gpu-commands", cpu)
        self.assertEqual(run.map_optimization_flags("all"), cpu + ["--gpu-commands"])

    def test_driving_scenarios_include_cab_and_live_mirrors(self):
        args = argparse.Namespace(case=[])
        cases = run.selected(args, "driving")
        self.assertEqual(len(cases), len({case["id"] for case in cases}))
        flags = {case["id"]: case["args"] for case in cases}
        audio = {case["id"] for case in cases if case.get("audio")}
        self.assertEqual(audio, {"kowloon-audio", "kowloon-1000m", "kowloon-short-mirrors",
                                 "kowloon-occlusion", "grundorf-audio",
                                "berlin-audio", "porto-audio", "london-audio"})
        self.assertEqual(flags["kowloon-audio"], flags["kowloon-120hz"])
        for city in ("grundorf", "berlin", "porto", "london"):
            self.assertEqual(flags[city + "-audio"],
                             flags[city + "-ui"] + ["--benchmark-hz", "120", "--baked-minimap"])
        self.assertEqual(flags["kowloon-1000m"], flags["kowloon-audio"] + ["--range", "1000"])
        self.assertEqual(flags["kowloon-short-mirrors"], flags["kowloon-1000m"] + ["--mirror-range", "350"])
        self.assertEqual(flags["kowloon-occlusion"], flags["kowloon-1000m"] + ["--static-occlusion"])
        self.assertEqual([case["id"] for case in cases if case.get("cpu")], ["kowloon-crowd"])
        self.assertIn("--minimap-buildings", flags["kowloon-perspective"])
        self.assertTrue({"--diagnostics", "--frame-chart"}.issubset(flags["kowloon-diagnostics"]))
        self.assertIn("--traffic-model", flags["kowloon-adaptive"])
        departure = next(c for c in run.selected(args, "maps") if c["id"] == "kowloon-cab")
        for case in cases:
            flags = run.driving_flags() + case["args"]
            self.assertIn("--driving-aids", flags)
            self.assertNotIn("--no-ui", flags)
            self.assertEqual(flags[flags.index("--camera")+1], "cab")
            self.assertEqual(flags[flags.index("--mirror-fps")+1], "0")
            if case.get("map_case") == "kowloon-cab":
                self.assertTrue(all(a in flags for a in departure["args"] if a != "--no-ui"))

    def test_partial_gpu_timings_preserve_sample_pairing(self):
        samples = [dict(frame_ms=t, simulation_ms=".1", scene_ms=".1", render_ms=".2",
                        ui_ms=".03", present_ms=".01", triangles="10", calls="2",
                        overlays="27", mirror_triangles="4", graphics_ms=g)
                   for t, g in [(".7", ".4"), ("20", ""), ("1", ".5")]]
        summary = run.sample_summary(samples, driving=True)
        self.assertEqual(summary["frames_under_1ms"], 1)
        self.assertEqual(summary["graphics_ms"]["samples"], 2)
        self.assertEqual(summary["paired_frame_ms"]["max"], 1)
        self.assertEqual(summary["paired_before_present_ms"]["max"], .99)
        self.assertEqual(summary["before_present_ms"]["max"], 19.99)
        self.assertEqual(summary["scene_to_submit_ms"]["median"], .89)
        self.assertEqual(summary["frame_ms"]["p99"], 20)
        self.assertEqual(summary["longest_run_at_least_1ms"], 2)
        self.assertEqual(summary["after_simulation_ms"]["median"], .9)
        self.assertEqual(summary["after_simulation_under_1ms"], 2)
        self.assertEqual(summary["slowest_frames"][0]["sample"], 2)
        self.assertIsNone(summary["slowest_frames"][0]["graphics_ms"])
        self.assertEqual(summary["slowest_frames"][1]["graphics_ms"], .5)
        ticks = run.sample_summary([dict(row, tick=tick) for row, tick in
                                    zip(samples, (10, 11, 11))])
        self.assertEqual(ticks["same_tick_frame_ms"]["median"], 1)
        self.assertEqual(ticks["advancing_frame_ms"]["median"], 20)
        mixed = run.sample_summary([dict(row, tick=tick, mirrors=mirrors, audio_ms=ms)
                                    for row, tick, mirrors, ms in
                                    zip(samples, (10, 11, 11), (0, 1, 0), (".01", ".02", ".03"))],
                                   audio=True)
        self.assertEqual(mixed["audio_ms"]["median"], .02)
        self.assertEqual([(group["steps"], group["mirrors"], group["frame_ms"]["median"])
                          for group in mixed["cadence"]], [(0, 0, 1), (1, 1, 20)])
        with self.assertRaises((RuntimeError, ValueError)):
            run.sample_summary(samples, audio=True)
        for field, value in (("graphics_ms", "nan"), ("ui_ms", "-1"),
                             ("overlays", "0"), ("mirror_triangles", "0")):
            with self.assertRaises((RuntimeError, ValueError)):
                run.sample_summary([dict(row, **{field: value}) for row in samples], driving=True)

    def test_tail_and_simulation_share_sample_identity(self):
        rows = [dict(frame_ms=str(t), simulation_ms=str(s), scene_ms=".1", render_ms=".1",
                     triangles="100", calls="2", sample=str(i), tick=str(i), graphics_ms="")
                for i, (t,s) in enumerate([(1.5,1.2), (.8,.1), (.9,.6), (2,.2), (1,.1), (.5,.1)], 10)]
        summary = run.sample_summary(rows)
        self.assertEqual(summary["longest_run_at_least_1ms"], 2)
        self.assertEqual(summary["after_simulation_under_1ms"], 5)
        self.assertAlmostEqual(summary["after_simulation_ms"]["median"], .55)
        self.assertNotIn("before_present_ms", summary)
        waits = run.sample_summary([dict(row, present_ms=str(wait)) for row, wait in
                                    zip(rows, (.2, .1, .1, 1.7, .2, .1))])
        self.assertEqual(waits["before_present_ms"]["max"], 1.3)
        self.assertEqual(waits["scene_to_submit_ms"]["max"], .7)
        self.assertNotIn("paired_before_present_ms", waits)
        with self.assertRaises(RuntimeError):
            run.sample_summary([dict(rows[0], present_ms=".4")])
        self.assertEqual([item["tick"] for item in summary["slowest_frames"]], [13,10,14,12,11])
        self.assertEqual(summary["slowest_frames"][1]["largest_host_stage"], "simulation_ms")
        exact = run.sample_summary([dict(rows[0], frame_ms="1.4", simulation_ms=".4")])
        self.assertEqual(exact["after_simulation_under_1ms"], 0)
        with self.assertRaises(RuntimeError):
            run.sample_summary([dict(rows[0], simulation_ms="2.3")])

    def test_synchronized_throughput(self):
        log = "benchmark_frames=3 synchronized=1 wall_ms=30.0 final_drain_ms=5 throughput_fps=100"
        self.assertEqual(run.throughput(log)["throughput_fps"], 100)
        for invalid in (log.replace("=1 ", "=0 "), log.replace("=100", "=nan")):
            with self.assertRaises(RuntimeError):
                run.throughput(invalid)

    def test_benchmark_compare_reconstructs_immutable_older_results(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            before, after = root / "old", root / "current"
            args = argparse.Namespace(baseline=before, candidate=after, binary=root / "sim",
                                      max_regression=10, output=root / "diff.json")
            for directory, frame in ((before, "1.2"), (after, ".8")):
                directory.mkdir()
                sample = directory / "one.csv"
                sample.write_text("frame_ms,simulation_ms,render_ms,scene_ms,calls,triangles,present_ms\n"
                                  f"{frame},.4,.2,.1,3,4,.1\n", encoding="utf-8")
                row = dict(id="one", sha256=run.digest(sample), throughput_fps=100)
                run.write_json(directory / "manifest.json", {"cases": [{"id": "one"}]})
                run.write_json(directory / "results.json", [row])
                (directory / "complete").touch()
            original = run.digest(before / "results.json")
            with patch.object(run, "execute", return_value=subprocess.CompletedProcess([], 0)):
                run.benchmark_compare(args)
            timings = run.read_json(args.output)[0]["timings"]
            self.assertEqual(timings["after_simulation_ms"]["p99"]["baseline"], .8)
            self.assertEqual(timings["before_present_ms"]["p95"]["candidate"], .7)
            self.assertEqual(timings["scene_to_submit_ms"]["median"]["baseline"], .7)
            self.assertEqual(timings["frames_under_1ms"], {"baseline": 0, "candidate": 1})
            self.assertEqual(run.digest(before / "results.json"), original)
            (before / "one.csv").write_text("modified", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "CSV changed"):
                run.benchmark_compare(args)

    def test_renderer_selection_for_both_providers(self):
        for key in ("OPENBUS_VULKAN_SOFTWARE", "LIBGL_ALWAYS_SOFTWARE"):
            self.assertEqual(run.environment(Path("case"), "software")[key], "1")
            with patch.dict(run.os.environ, {key: "1"}):
                self.assertNotIn(key, run.environment(Path("case"), "hardware"))

    def test_map_cases_select_distinct_installed_maps(self):
        cases = run.selected(argparse.Namespace(case=[]), "maps")
        self.assertEqual(len({c["id"] for c in cases}), len(cases))
        maps = {c["args"][c["args"].index("--map") + 1] for c in cases}
        self.assertEqual(len(maps), len(cases))
        self.assertTrue(all(c["purpose"] and c["frames"] > 0 for c in cases))

    def test_saved_situation_directory_is_recorded(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            archived = root / "old_Situations"
            archived.mkdir()
            (archived / "Linie 5.osn").touch()
            args = argparse.Namespace(case=["^berlin-saved-cab$"], game_dir=root,
                                      situation_dir=Path("old_Situations"))
            case = run.selected(args, "visual")[0]
            self.assertIn("old_Situations/Linie 5.osn", case["args"])
            args.situation_dir = None
            self.assertIn("Linie 5.osn", run.selected(args, "visual")[0]["args"])

    def test_wrong_data_cannot_pass(self):
        fake = subprocess.CompletedProcess([], 0, "number=0\nelevation_m=0\nnormal=0 1 0\n", "")
        with patch.object(run, "execute", return_value=fake):
            with self.assertRaises(RuntimeError):
                run.data_tests(Path("wrong-core"))

    def test_view_matrix_has_unique_complete_pairs(self):
        cases = view_cases()
        by_id = {case["id"]: case for case in cases}
        self.assertEqual(len(cases), len(by_id))
        for case in cases:
            if "control" in case:
                off = by_id[case["control"]]
                self.assertEqual(off["control_for"], case["id"])
                self.assertEqual(off["args"][:len(case["args"])], case["args"])
                self.assertEqual(off["layer"], case["layer"])
                self.assertGreater(case["min_effect"], 0)
        for pattern in ("^d92-d12-a000$", "^d92-d12-a000-control$"):
            selected = run.selected(argparse.Namespace(case=[pattern]), "views")
            self.assertEqual([case["id"] for case in selected],
                             ["d92-d12-a000", "d92-d12-a000-control"])

    def test_scene_layer_and_body_are_required(self):
        case = {"layer": "player", "expected_body": "complete"}
        report = {"schema": "omsi-native-scene/v1", "tables": {
            "summary": {"rows": [[k, v, ""] for k, v in {
                "body": "complete", "visible": 2, "culled": 0, "opaque": 1,
                "transparent": 1, "triangles": 3}.items()]},
            "layers": {"rows": [["player", True, 2, 2, ""]]}}}
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "scene.json"
            run.write_json(path, report)
            self.assertEqual(run.scene_checks(case, path)["layer_kept"], 2)
            report["tables"]["layers"]["rows"][0][3] = 0
            run.write_json(path, report)
            with self.assertRaises(RuntimeError):
                run.scene_checks(case, path)
            report["tables"]["layers"]["rows"][0][3] = 2
            report["tables"]["summary"]["rows"][0][1] = "generated"
            run.write_json(path, report)
            with self.assertRaises(RuntimeError):
                run.scene_checks(case, path)

    def test_asset_inventory_detects_content_change(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            directory = root / "Vehicles"
            directory.mkdir()
            asset = directory / "sample.bus"
            asset.write_text("initial")
            first = run.content_signature(root)
            self.assertEqual(first["files"], 1)
            self.assertEqual(first, run.content_signature(root))
            asset.write_text("changed vehicle data")
            self.assertNotEqual(first, run.content_signature(root))

    def test_mutation_catalog_anchors(self):
        entries = mutation_runner.catalog(run.ROOT, "all")
        self.assertEqual(len(entries), len({entry["id"] for entry in entries}))
        for entry in entries:
            source = (run.ROOT / entry["file"]).read_bytes()
            old, new = mutation_runner.patch_bytes(source,entry["old"],entry["new"])
            self.assertEqual(source.count(old),1,entry["id"])
            self.assertNotEqual(old,new)
        self.assertTrue(all(not entry["desktop"] for entry in mutation_runner.catalog(run.ROOT,"systems")))
        self.assertTrue(all(entry["desktop"] for entry in mutation_runner.catalog(run.ROOT,"desktop")))
        subset = mutation_runner.select(entries,["^traffic$"])
        self.assertTrue(subset and all(entry["domain"]=="traffic" for entry in subset))

    def test_mutation_verdict_distinguishes_failures(self):
        self.assertEqual(mutation_runner.test_verdict(0,"100% tests passed"),("survived",[]))
        self.assertEqual(mutation_runner.test_verdict(8,"  1 - vehicle (Failed)"),("killed",["vehicle"]))
        self.assertEqual(mutation_runner.test_verdict(8,"  1 - vehicle (Timeout)"),("test-timeout",["vehicle"]))
        self.assertEqual(mutation_runner.test_verdict(8,"  1 - vehicle (Not Run)"),("test-error",["vehicle"]))
        self.assertEqual(mutation_runner.test_verdict(0,"***Skipped\n100% tests passed"),("test-error",[]))
        self.assertEqual(mutation_runner.test_verdict(8,"No tests were found!!!"),("test-error",[]))
        self.assertEqual(mutation_runner.test_verdict(None,"killed process"),("test-timeout",[]))

    def test_mutation_campaign_restores_source_and_separates_build_errors(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder)/"project"
            for name in ("native","tests/quality","examples"):
                (root/name).mkdir(parents=True)
            source=root/"native/fixture.cpp"
            source.write_text("original")
            (root/"CMakeLists.txt").write_text("")
            run.write_json(root/"CMakePresets.json", {"version": 2})
            manifest=[{"domain":"fixture","targets":["fixture-test"],"tests":["fixture"],
                       "mutations":[["kill","native/fixture.cpp","original","changed"],
                                    ["compile-error","native/fixture.cpp","original","broken"]]}]
            run.write_json(root/"tests/quality/system_mutations.json",manifest)
            output=Path(folder)/"results"
            def fake(argv,cwd,timeout):
                text=(cwd/"native/fixture.cpp").read_text()
                if argv[0]=="cmake" and "--build" in argv:
                    return (1,"compiler error") if text=="broken" else (0,"built")
                if argv[0]=="ctest" and "--show-only=json-v1" in argv:
                    return 0,'{"tests":[{"name":"fixture"}]}'
                if argv[0]=="ctest":
                    return (8,"  1 - fixture (Failed)") if text=="changed" else (0,"100% tests passed")
                self.assertIn("--preset", argv)
                self.assertEqual(argv[argv.index("--preset") + 1], "windows-clang-headless")
                self.assertIn("-DFIXTURE=ON", argv)
                self.assertEqual(run.read_json(cwd/"CMakePresets.json"), {"version": 2})
                return 0,"configured"
            args=argparse.Namespace(suite="systems",case=None,list=False,output=output,jobs=1,
                                    build_timeout=30,test_timeout=30,preset="windows-clang-headless",cmake_arg=["-DFIXTURE=ON"])
            with patch.object(mutation_runner,"command",side_effect=fake):
                with self.assertRaisesRegex(RuntimeError,"invalid mutations"):
                    mutation_runner.run_mutations(args,root)
            self.assertEqual(source.read_text(),"original")
            rows=run.read_json(output/"results.json")
            self.assertEqual([row["status"] for row in rows],["killed","build-error"])
            self.assertEqual(rows[0]["failed_tests"],["fixture"])
            self.assertEqual(run.read_json(output/"summary.json")["mutation_score"],1)
            self.assertIn("100% tests passed",(output/"restored.log").read_text())

    def test_mutation_preserves_crlf(self):
        original=b"first\r\nsecond\r\nthird\r\n"
        old,new=mutation_runner.patch_bytes(original,"first\nsecond","first\nreplacement")
        self.assertEqual(original.replace(old,new),b"first\r\nreplacement\r\nthird\r\n")

    def test_mask_rejects_a_vanishing_small_object(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow is required for image comparison checks")
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            reference, candidate = root / "reference", root / "candidate"
            reference.mkdir(); candidate.mkdir()
            case = {"id": "bus", "control": "bus-control", "purpose": "Small bus", "min_effect": .0001}
            for directory, color in ((reference, (255, 0, 0)), (candidate, (0, 255, 0))):
                background = Image.new("RGB", (100, 100), "black")
                background.save(directory / "bus-control.png")
                picture = background.copy()
                picture.putpixel((50, 50), color)
                picture.save(directory / "bus.png")
                run.effect_masks(directory, [case])
            result = run.compare_effect(reference, candidate, "bus", 8)
            self.assertEqual(result["mask_iou"], 1)
            self.assertEqual(result["subject_changed_fraction"], 1)
            Image.new("RGB", (100, 100), "black").save(candidate / "bus.png")
            with self.assertRaises(RuntimeError):
                run.effect_masks(candidate, [case])


if __name__ == "__main__":
    unittest.main()
