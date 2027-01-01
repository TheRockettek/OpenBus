"""Regression checks for the quality runner itself, including optimized Python."""
import argparse
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import run
import driving_checks
import ride_report
import route_checks
import mutation_runner
from view_cases import view_cases


class RunnerTests(unittest.TestCase):
    def test_service_modes_check_clearance_and_protect_the_route(self):
        case, = run.selected(argparse.Namespace(case=["^berlin-line5$"]), "routes")
        self.assertEqual(case["calls"], 30)
        visits = [dict(stop=i, run=0, name=f"Stop <{i}>", boarded=1, alighted=1)
                  for i in range(case["calls"])]
        pole = dict(kind="auto_overlap", object=78, tile=dict(index=4), peak=103)
        before = dict(schema="openbus-route-audit/v1", map="Berlin-Spandau", schedule="5", bus="bus",
                      body_checks=True, junction_grades=False, auto_clearance=False, tyre_response=0, passenger_balance=0,
                      suspension_response=0, parked=True, resets=0, end_reason="parked", expected=30,
                      served=30, boarded=30, alighted=30, onboard=0, guide_issues=[], visits=visits,
                      ticks=2000, wheel_samples=8000, missing_surface_ticks=0, omitted_samples=0, impacts=0,
                      max_step_m=.9, max_travel_m=1.23, max_axle_split_m=.2, distance_m=10000,
                      events=[pole, dict(kind="step_m")])
        after = before | dict(junction_grades=True, max_travel_m=.3, max_step_m=.15,
                              events=[pole | dict(peak=101)])
        predictive = after | dict(auto_clearance=True, events=[])
        result = route_checks.compare(case, before, after, predictive)
        self.assertEqual(result["vanilla"]["wheel_events"], 1)
        self.assertEqual(result["fitted"]["wheel_events"], 0)
        page = route_checks.document([case | result | dict(status="pass")])
        self.assertIn("Stop &lt;0&gt;", page)
        self.assertIn("Tile 4 · Object 78 · Fitted tick 101", page)
        self.assertIn('href="berlin-line5-fitted.json"', page)
        self.assertIn('href="berlin-line5-predictive.json"', page)
        self.assertIn('1 → 1 → 0', page)
        moved = [visits[0] | dict(boarded=2), visits[1] | dict(boarded=0), *visits[2:]]
        for bad in (dict(visits=moved), dict(auto_clearance=False), dict(events=[pole]),
                    dict(events=[dict(kind="travel_m")]), dict(max_step_m=.2)):
            with self.subTest(bad=bad), self.assertRaises(RuntimeError):
                route_checks.compare(case, before, after, predictive | bad)
        for bad in (dict(bus="different"), dict(tyre_response=50), dict(junction_grades=False),
                    dict(visits=visits[:-1]), dict(visits=[visits[0] | dict(run=2)] + visits[1:]),
                    dict(boarded=31), dict(resets=1), dict(wheel_samples=7999), dict(omitted_samples=1),
                    dict(max_step_m=.18), dict(max_travel_m=.35), dict(distance_m=float("nan")),
                    dict(events=[dict(kind="travel_m")]), dict(events=[pole, pole]),
                    dict(events=[pole | dict(object=79)]), dict(events=[pole | dict(tile=dict(index=3))])):
            with self.subTest(bad=bad), self.assertRaises(RuntimeError):
                route_checks.compare(case, before, after | bad, predictive)
        self.assertNotIn("<unsafe>", route_checks.document([case | dict(status="review", error="<unsafe>")]))

    def test_service_failures_retain_the_evidence_and_reject_reuse(self):
        cases = run.selected(argparse.Namespace(case=["^berlin-depot$"]), "routes")
        with tempfile.TemporaryDirectory() as temp:
            output = Path(temp) / "results"
            args = argparse.Namespace(binary=Path(__file__), game_dir=Path(temp), output=output)
            with patch("run.execute", return_value=subprocess.CompletedProcess([], 2, "", "missing trip")):
                with self.assertRaisesRegex(RuntimeError, "Service differences"):
                    run.run_routes(args, cases)
            self.assertIn("missing trip", (output / "berlin-depot-vanilla.log").read_text(encoding="utf-8"))
            self.assertIn("Review", (output / "routes.html").read_text(encoding="utf-8"))
            with self.assertRaises(FileExistsError):
                run.run_routes(args, cases)

    def test_hud_preview_requires_matching_active_and_hidden_controls(self):
        cases = run.selected(argparse.Namespace(case=["^ui-hud-preview$"]), "visual")
        self.assertEqual({c["id"] for c in cases}, {"ui-hud-preview", "ui-hud-active", "ui-hud-hidden"})
        self.assertEqual(len({c["settings_sha256"] for c in cases}), 1)
        for case in cases:
            self.assertIn("--capture-initial", case["args"])
            self.assertEqual(case["frames"], 1)
        good = dict(size=(1152, 675), bounds=(389, 315, 763, 351),
                    pixels=13000, covered=0, visible=90000)
        driving_checks.check_hud_delta(**good)
        for bad in [dict(bounds=None), dict(bounds=(12, 8, 1120, 600)), dict(pixels=10),
                    dict(covered=1), dict(visible=0)]:
            with self.assertRaises(RuntimeError):
                driving_checks.check_hud_delta(**(good | bad))

    def test_ride_variants_share_a_replay_and_physical_controls(self):
        cases = run.selected(argparse.Namespace(case=["^porto-108-full$"]), "ride")
        self.assertEqual([c["variant"] for c in cases], ["vanilla", "off", "full"])
        self.assertEqual(len({c["drive_sha256"] for c in cases}), 1)
        self.assertEqual({c["frames"] for c in cases}, {265})
        for case, strength in zip(cases[1:], ("0", "100"), strict=True):
            self.assertEqual(case["args"][:-6], cases[0]["args"])
            self.assertEqual(case["args"][-6:], ["--tyre-response", strength, "--suspension-response",
                                                 strength, "--passenger-balance", strength])

    def test_isolated_responses_use_matching_weights_and_inputs(self):
        for name, expected in (("grundorf-snow-braking", ["100", "0", "0"]),
                               ("grundorf-articulated", ["0", "0", "100"])):
            vanilla, off, full = run.selected(argparse.Namespace(case=[name]), "ride")
            self.assertEqual(vanilla["args"], full["args"][:-6])
            self.assertEqual(off["args"][-5::2], ["0"] * 3)
            self.assertEqual(full["args"][-5::2], expected)
        with self.assertRaises(RuntimeError):
            list(driving_checks.ride_cases([{"response": "invalid"}]))

        case = dict(ride="test", min_speed_change_mps=.05, min_tail_load_change_N=250)
        base = dict(load_N=[2000, 1000], speed_mps=10, onboard=20, tail_load_N=1000, tail_riders=12)
        good = base | dict(load_N=[1500, 1500], speed_mps=10.2, tail_load_N=1500)
        self.assertEqual(driving_checks.response_change(case, base, good)["tail_load_change_N"], 500)
        for bad in (dict(load_N=base["load_N"]), dict(speed_mps=9.9), dict(onboard=21),
                    dict(tail_load_N=990), dict(tail_riders=13)):
            with self.assertRaises(RuntimeError):
                driving_checks.response_change(case, base, good | bad)

    def test_clearance_requires_a_measured_sideways_change(self):
        original, off, on = run.selected(argparse.Namespace(case=["berlin-return-clearance"]), "ride")
        self.assertEqual(off["args"], original["args"] + ["--no-auto-clearance"])
        self.assertEqual(on["args"], original["args"] + ["--auto-clearance"])

        def wheels(offset):
            # A quarter turn makes left point along the positive Z axis.
            return dict(load_N=[1100 + offset, 1200], speed_mps=3, distance_m=100, onboard=5, tail_load_N=0,
                        patches=dict(columns=["z", "x"], rows=[[1 + offset, 1], [-1 + offset, 1]]))

        baseline, shifted = wheels(0), wheels(.2)
        result = driving_checks.response_change(on, baseline, shifted)
        self.assertAlmostEqual(result["left_shift_m"], .2)
        for bad in (wheels(-.2), wheels(.8), shifted | dict(speed_mps=2.6),
                    shifted | dict(distance_m=99), shifted | dict(onboard=4)):
            with self.subTest(bad=bad), self.assertRaises(RuntimeError):
                driving_checks.response_change(on, baseline, bad)

    def test_junction_requires_a_real_step_and_complete_fitted_support(self):
        default, off, full = run.selected(argparse.Namespace(case=["berlin-junction"]), "ride")
        self.assertEqual(off["args"], default["args"] + ["--no-junction-grades"])
        self.assertEqual(full["args"], default["args"] + ["--junction-grades"])
        self.assertEqual(default["drive_sha256"], full["drive_sha256"])
        before = dict(load_N=[0, 0, 21000, 21000], height_span_m=.9, speed_mps=8, onboard=0,
                      tail_load_N=0, distance_m=30)
        after = before | dict(load_N=[24000, 24000, 27000, 27000], height_span_m=.004)
        result = driving_checks.response_change(full, before, after)
        for old, new in [(before | dict(height_span_m=0), after),
                         (before, after | dict(height_span_m=.03)),
                         (before, after | dict(load_N=[100, 10, 10, 0]))]:
            with self.assertRaises(RuntimeError):
                driving_checks.response_change(full, old, new)
        page = ride_report.document([(full, dict(vanilla=before, full=after, enabled_changed_pixels=42, **result))])
        self.assertIn("900 → 4 mm", page)
        self.assertIn("Fitted · junction slopes", page)

    def test_local_ride_page_links_existing_images_and_load_deltas(self):
        case = dict(ride="test-bus", frames=100, response="passenger-balance",
                    purpose="Cabin <front> & rear", min_tail_riders=2)
        vanilla = dict(speed_mps=10, onboard=4, distance_m=18, load_N=[1120, 1220])
        full = vanilla | dict(tail_riders=2, load_N=[1020, 1320])
        result = dict(vanilla=vanilla, full=full, enabled_changed_pixels=111,
                      tail_load_change_N=100)
        page = ride_report.document([(case, result)])
        self.assertIn("Cabin &lt;front&gt; &amp; rear", page)
        self.assertIn("2 in rear section", page)
        self.assertIn("100% · passenger balance", page)
        for suffix in ("-full.png", "-vanilla.png", "-off.png", "-comparison.json", "-full.json"):
            self.assertIn("test-bus" + suffix, page)
        self.assertEqual(page.count('type="range"'), 1)
        self.assertIn(">+100</td>", page)
        self.assertIn(">-100</td>", page)
        self.assertNotIn("https://", page)

    def test_wheel_metrics_require_a_complete_ordered_survey(self):
        case = {"frames": 265, "axles": 1, "min_riders": 5}
        columns = ["wheel", "support", "normal_x", "normal_y", "normal_z", "travel_m",
                   "slip_mps", "load_N", "section"]
        rows = [[name, "road", 0, 1, 0, -.15, .02, 25000, 0] for name in ("0 L", "0 R")]
        stats = [["speed", 4, "m/s"], ["distance", 26, "m"], ["current_load", 5, ""]]
        scene = {"tick": 265, "tables": {"summary": {"rows": stats},
                 "wheels": {"omitted": 0, "columns": columns, "rows": rows}}}
        self.assertEqual(driving_checks.wheel_metrics(case, scene)["onboard"], 5)
        scene["tables"]["scripts"] = {"rows": [["local", "streetcond", 2, "number"]]}
        scene["tables"]["people"] = {"columns": ["role", "section"],
                                     "rows": [["passenger", 1], ["walker", "world"]]}
        for row in rows:
            row[8] = 1
        linked = case | dict(min_tail_riders=1, streetcond=2, require_road=True)
        metrics = driving_checks.wheel_metrics(linked, scene)
        self.assertEqual((metrics["tail_load_N"], metrics["tail_riders"]), (50000, 1))
        for bad in (dict(min_tail_riders=2), dict(streetcond=0)):
            with self.assertRaises(RuntimeError):
                driving_checks.wheel_metrics(linked | bad, scene)
        rows[0][1] = "terrain"
        with self.assertRaises(RuntimeError):
            driving_checks.wheel_metrics(linked, scene)
        rows[0][1] = "road"
        for column, bad in [(0, "0 R"), (1, "other"), (3, -1), (5, .7), (6, float("nan")), (7, -3)]:
            old, rows[0][column] = rows[0][column], bad
            with self.assertRaises(RuntimeError):
                driving_checks.wheel_metrics(case, scene)
            rows[0][column] = old
        rows.pop()
        with self.assertRaises(RuntimeError):
            driving_checks.wheel_metrics(case, scene)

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

    def test_streaming_uses_live_driving_workloads(self):
        args = argparse.Namespace(case=[])
        drives = {c["id"]: c["args"] for c in run.selected(args, "driving")}
        cases = run.selected(args, "streaming")
        self.assertEqual(len(cases), len({c["id"] for c in cases}))
        for case in cases:
            self.assertEqual(case["args"], drives[case["drive_case"]] + ["--render-every-frame"])
            self.assertGreater(case["frames"], 360)
            self.assertNotIn("--frame-chart", case["args"])
            self.assertFalse(any(a.startswith("--benchmark") for a in case["args"]))

    def test_streaming_requires_all_renders_and_ticks(self):
        with tempfile.TemporaryDirectory() as folder:
            trace = Path(folder) / "trace.csv"
            trace.write_text("tick,time_s\n0,0.02\n1,0.04\n", encoding="utf-8")
            result = run.check_streaming("rendered_frames=2\n", trace, 2)
            self.assertEqual(result, {"rendered_frames": 2, "trace_sha256": run.digest(trace)})
            for short in ("", "rendered_frames=1"):
                with self.assertRaisesRegex(RuntimeError, "intermediate"):
                    run.check_streaming(short, trace, 2)
            with self.assertRaisesRegex(RuntimeError, "number"):
                run.check_streaming("rendered_frames=3", trace, 3)
            trace.write_text("tick\n0\n2\n", encoding="utf-8")
            with self.assertRaisesRegex(RuntimeError, "Unexpected"):
                run.check_streaming("rendered_frames=2", trace, 2)

    def test_streaming_rejects_invisible_changes(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest("Pillow is required for image comparison checks")
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            before, after = root / "before", root / "after"
            before.mkdir()
            after.mkdir()
            args = argparse.Namespace(baseline=before, output=after, game_dir=root, suite="streaming",
                                      renderer="hardware", size="2x2", allow_device_change=False,
                                      pixel_delta=0, changed_fraction=0, mean_delta=0)
            cases = [{"id": "turn", "frames": 2}]
            run.write_json(before / "manifest.json", dict(cases=cases, game_dir=str(root),
                                                          renderer=args.renderer, size=args.size,
                                                          reference_flags=run.driving_flags()))
            (before / "complete").touch()
            for directory in (before, after):
                Image.new("RGB", (2, 2), "green").save(directory / "turn.png")
            run.write_json(before / "turn.json", {"tick": 2})
            trace = before / "turn.csv"
            trace.write_text("tick\n0\n1\n", encoding="utf-8")
            row = dict(id="turn", device="test", workload={"triangles": 1}, rendered_frames=2,
                       sha256=run.digest(before / "turn.png"), scene_sha256=run.digest(before / "turn.json"),
                       trace_sha256=run.digest(trace))
            run.write_json(before / "results.json", [row])
            with patch.object(run, "run_cases"):
                run.write_json(after / "results.json", [row])
                run.compare(args, cases)
                for key in ("trace_sha256", "scene_sha256", "workload"):
                    run.write_json(after / "results.json", [dict(row, **{key: "changed"})])
                    with self.assertRaisesRegex(RuntimeError, "Visual regressions"):
                        run.compare(args, cases)
                with patch.object(run, "driving_flags", return_value=["--no-ui"]):
                    with self.assertRaisesRegex(RuntimeError, "Driving flags differ"):
                        run.compare(args, cases)
                trace.write_text("tick\n0\n2\n", encoding="utf-8")
                with self.assertRaisesRegex(RuntimeError, "Baseline trace changed"):
                    run.compare(args, cases)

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

    def test_host_frame_budgets(self):
        # Include both sides of the 120 Hz boundary at CSV precision.
        frames = (8.333333, 8.333334, 17, 18, 4, 9, 3, 20)
        rows = [dict(frame_ms=str(t), simulation_ms=".1", scene_ms=".2",
                     render_ms=".3", calls="1", triangles="2") for t in frames]
        self.assertEqual(run.sample_summary(rows)["frame_budgets"], {
            "60": {"over": 3, "longest_run": 2},
            "120": {"over": 5, "longest_run": 3},
            "240": {"over": 6, "longest_run": 4},
        })
        self.assertEqual(run.frame_budgets([{"frame_ms": 1000 / 120}])["120"],
                         {"over": 0, "longest_run": 0})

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
                if directory == before:
                    # Older summaries can have a distribution without the peak.
                    row["frame_ms"] = {"median": 1.2, "p95": 1.2, "p99": 1.2}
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
            self.assertEqual(timings["frame_ms"]["max"]["baseline"], 1.2)
            self.assertEqual(timings["frame_budgets"]["baseline"]["120"],
                             {"over": 0, "longest_run": 0})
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
