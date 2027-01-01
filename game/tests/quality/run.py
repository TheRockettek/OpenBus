#!/usr/bin/env python3
"""Reproducible visual, data, mutation and performance checks."""
import argparse
import csv
import hashlib
import heapq
import html
import json
import math
import os
import platform
from pathlib import Path
import re
import shutil
import statistics
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent

from view_cases import view_cases
import driving_checks
import ride_report
import route_checks
from driving_checks import changed_mask


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def execute(command, cwd=ROOT, env=None, timeout=180):
    return subprocess.run([str(arg) for arg in command], cwd=cwd, env=env,
                          capture_output=True, text=True, encoding="utf-8", timeout=timeout)


def required(command, **kwargs):
    result = execute(command, **kwargs)
    if result.returncode:
        raise RuntimeError(f"{command}: {result.returncode}\n{result.stdout}\n{result.stderr}")
    return result


def check(condition, detail):
    if not condition:
        raise RuntimeError(detail)


def data_tests(core):
    cases = read_json(HERE / "data.json")
    for case in cases:
        result = execute([core, *case["args"]])
        if case.get("error"):
            check(result.returncode != 0, case)
            continue
        check(result.returncode == 0, result.stderr)
        match = re.search(r"^number=(.*)$", result.stdout, re.M)
        if "number" in case:
            check(match and math.isclose(float(match[1]), case["number"], abs_tol=1e-5), (case, result.stdout))
        if "string" in case:
            check("string=" + json.dumps(case["string"], ensure_ascii=False) in result.stdout, (case, result.stdout))
    # Systematic operand order and signed boundary cases, independent of the VM.
    count = 0
    for a in (-13, -1, 0, 1, 17):
        for b in (-5, 0, 2, 11):
            for op, expected in (("+", a+b), ("-", a-b), ("*", a*b),
                                 ("/", a/b if b else 0), ("<", int(a<b)),
                                 (">=", int(a>=b)), ("=", int(a==b))):
                result = required([core, "eval", f"{a} {b} {op}"])
                value = float(re.search(r"^number=(.*)$", result.stdout, re.M)[1])
                check(math.isclose(value, expected, rel_tol=1e-5, abs_tol=1e-5), (a,b,op,value))
                count += 1
    # A synthetic plane has an analytic height and normal at every vertex and
    # every position inside a cell, independent of triangle subdivision.
    with tempfile.TemporaryDirectory(prefix="openbus-plane-") as folder:
        path = Path(folder)
        (path / "global.cfg").write_text("[map]\n0\n0\nplane.map\n")
        heights = [10 + 2*x - 3*z for z in range(61) for x in range(61)]
        grid = path / "plane.map.terrain"
        grid.write_bytes(struct.pack("<I3721f", 60, *heights))
        for x in (0, 2.5, 5, 123.25, 299, 300):
            for z in (0, 1.25, 5, 87.5, 300):
                result = required([core, "map", path, "--tile", 0, 0, "--point", x, z])
                fields = dict(line.split("=", 1) for line in result.stdout.splitlines() if "=" in line)
                expected = 10 + .4*x - .6*z
                check(math.isclose(float(fields["elevation_m"]), expected, abs_tol=1e-4), (x,z,fields))
                normal = list(map(float, fields["normal"].split()))
                length = math.sqrt(.4**2 + 1 + .6**2)
                check(len(normal) == 3 and all(math.isclose(a, b/length, abs_tol=1e-5)
                           for a, b in zip(normal, (-.4, 1, .6))), normal)
                count += 1
        for x, z in ((-1,0), (301,0), (0,-1), (0,301)):
            check(execute([core, "map", path, "--tile", 0, 0, "--point", x, z]).returncode != 0, (x, z))
            count += 1
    print(f"Passed {len(cases) + count} data cases")


def selected(args, key):
    if key == "views":
        cases = view_cases()
    else:
        manifest = read_json(HERE / "scenarios.json")
        cases = manifest[key]
        if key == "ride":
            cases = list(driving_checks.ride_cases(cases))
        if key in ("driving", "streaming"):
            # Reuse the exact installed vehicle, livery and departure in
            # the capture manifest. Save resolved arguments in each run.
            maps = {case["id"]: case["args"] for case in manifest["maps"]}
            for case in manifest["driving"]:
                if "map_case" in case:
                    case["args"] = [a for a in maps[case["map_case"]] if a != "--no-ui"] + case["args"]
            if key == "streaming":
                drives = {case["id"]: case["args"] for case in manifest["driving"]}
                for case in cases:
                    case["args"] = [*drives[case["drive_case"]], "--render-every-frame"]
    if args.case:
        names = {case["id"] for case in cases if any(re.search(pattern, case["id"]) for pattern in args.case)}
        if key == "ride":
            # Always capture the matching Vanilla, zero and full-strength runs.
            groups = {case["ride"] for case in cases if case["id"] in names}
            names.update(case["id"] for case in cases if case["ride"] in groups)
        for case in cases:
            if case["id"] in names:
                names.update(case[k] for k in ("control", "control_for", "active_hud", "hidden_hud")
                             if k in case)
        cases = [case for case in cases if case["id"] in names]
    if not cases:
        raise ValueError("No scenarios matched")
    for case in cases:
        flags = case["args"]
        if "--settings" in flags:
            profile = ROOT / flags[flags.index("--settings") + 1]
            case["settings_sha256"] = digest(profile)
        if "ride" in case and "--drive" in flags:
            case["drive_sha256"] = digest(ROOT / flags[flags.index("--drive") + 1])
    situation_dir = getattr(args, "situation_dir", None)
    if situation_dir is not None:
        root = args.game_dir.resolve()
        folder = (root / situation_dir).resolve()
        check(folder.is_dir() and folder.is_relative_to(root),
              "Situation directory must exist inside the game root")
        # Record the actual relative filename in the selected scenario so
        # comparisons require the same saved situation as the reference.
        for case in cases:
            flags = case["args"]
            if "--situation" in flags:
                index = flags.index("--situation") + 1
                name = Path(flags[index])
                if name.name == flags[index]:
                    file = folder / name
                    check(file.is_file(), f"Missing saved situation: {file}")
                    flags[index] = file.relative_to(root).as_posix()
    return cases


def environment(output, renderer):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy",
               OPENBUS_STEAM_API_PATH=str(output / "disabled-steam-api"),
               XDG_CONFIG_HOME=str(output / "config"), XDG_DATA_HOME=str(output / "data"),
               XDG_CACHE_HOME=str(output / "cache"), XDG_STATE_HOME=str(output / "state"))
    if os.name != "nt":
        env.setdefault("SDL_VIDEO_DRIVER", "offscreen")
    if renderer == "software":
        env["OPENBUS_VULKAN_SOFTWARE"] = "1"
        # Retained reference executables still use the Mesa GL driver.
        env["LIBGL_ALWAYS_SOFTWARE"] = "1"
    else:
        env.pop("OPENBUS_VULKAN_SOFTWARE", None)
        env.pop("LIBGL_ALWAYS_SOFTWARE", None)
    return env


def graphics_details(log):
    """Read both providers' diagnostics, including archived capture logs."""
    device = re.search(r"^(?:OpenGL|Diligent Vulkan|Graphics device) .+$", log, re.M)
    check(device, "Missing graphics device information")
    problem = re.search(r"^Diligent (?:error:|warning: Space in dynamic heap).*$", log, re.M)
    if problem:
        raise RuntimeError(problem[0])
    summary = re.search(r"^visible=.+$", log, re.M)
    check(summary, "Missing graphics workload")
    fields = dict(re.findall(r"(\w+)=(\d+)\b", summary[0]))
    keys = ("visible", "culled", "draw_calls", "triangles", "mirrors", "mirror_triangles")
    result = {"device": device[0], "workload": {key: int(fields[key]) for key in keys}}
    if "geometry_buffer_bytes" in fields:
        result["geometry_buffer_bytes"] = int(fields["geometry_buffer_bytes"])
    mesh = re.search(r"^meshopt_meshes=.+$", log, re.M)
    if mesh:
        result["mesh_optimization"] = {key: int(value) for key, value in re.findall(r"(\w+)=(\d+)\b", mesh[0])}
    return result


def scene_checks(case, path):
    report = read_json(path)
    if report.get("schema") != "omsi-native-scene/v1":
        raise ValueError("Unknown scene report schema")
    tables = report["tables"]
    summary = {row[0]: row[1] for row in tables["summary"]["rows"]}
    layers = {row[0]: row[1:4] for row in tables["layers"]["rows"]}
    enabled, source, kept = layers[case["layer"]]
    if case.get("control_for"):
        check(not enabled and source > 0 and kept == 0, f"Layer-off control did not hide {case['layer']}")
    else:
        check(enabled and kept > 0, f"Missing source layer {case['layer']}")
    if case.get("expected_body"):
        check(summary["body"] == case["expected_body"], f"Vehicle body is {summary['body']}, expected {case['expected_body']}")
    check(summary["visible"] > 0 and summary["triangles"] > 0, "Empty render plan")
    return {"layer_source": source, "layer_kept": kept,
            **{k: summary[k] for k in ("visible", "culled", "opaque", "transparent", "triangles")}}


def effect_masks(output, cases):
    from PIL import Image
    rows = []
    for case in cases:
        if "control" not in case:
            continue
        name = case["id"]
        with Image.open(output / (name + ".png")) as full, Image.open(output / (case["control"] + ".png")) as off:
            mask = changed_mask(full, off)
            fraction = mask.histogram()[255] / (mask.width * mask.height)
            mask.save(output / (name + "-mask.png"))
        rows.append({"id": name, "effect_fraction": fraction, "mask_sha256": digest(output / (name + "-mask.png")), "pass": fraction >= case["min_effect"]})
    write_json(output / "effects.json", rows)
    cards = []
    for case in cases:
        if "control" not in case:
            continue
        name = case["id"]
        row = next(r for r in rows if r["id"] == name)
        cards.append(f'<section><h2>{html.escape(name)} — {"PASS" if row["pass"] else "FAIL"}</h2>'
                     f'<p>{html.escape(case["purpose"])}. Layer effect: {row["effect_fraction"]:.3%}</p>'
                     f'<div><figure><img loading="lazy" src="{name}.png"><figcaption>Full scene</figcaption></figure>'
                     f'<figure><img loading="lazy" src="{case["control"]}.png"><figcaption>Layer hidden</figcaption></figure>'
                     f'<figure><img loading="lazy" src="{name}-mask.png"><figcaption>Visible contribution</figcaption></figure></div></section>')
    (output / "views.html").write_text('<!doctype html><meta charset="utf-8"><title>OpenBus view matrix</title>'
        '<style>body{font:16px system-ui;margin:24px;color:#222}section{border-top:1px solid #ddd}section div{display:flex;gap:12px}figure{margin:0;flex:1}img{width:100%}</style>'
        '<h1>OpenBus view matrix</h1>' + "".join(cards), encoding="utf-8")
    if not all(row["pass"] for row in rows):
        raise RuntimeError(f"Layer visibility failures: {output / 'effects.json'}")


def compare_effect(baseline, actual, name, pixel_delta):
    from PIL import Image, ImageChops
    with Image.open(baseline / (name + "-mask.png")) as old_mask, Image.open(actual / (name + "-mask.png")) as new_mask:
        union = ImageChops.lighter(old_mask, new_mask)
        intersection = ImageChops.darker(old_mask, new_mask)
        count = union.histogram()[255]
        iou = intersection.histogram()[255] / max(1, count)
    with Image.open(baseline / (name + ".png")) as old, Image.open(actual / (name + ".png")) as new:
        changed = ImageChops.darker(changed_mask(old, new, pixel_delta), union).histogram()[255]
    return {"mask_iou": iou, "subject_changed_fraction": changed / max(1, count)}


def content_signature(root):
    """Local metadata fingerprint for the asset trees used by the view matrix."""
    sha = hashlib.sha256()
    count = 0
    # Both maps are included even if --case selects a subset of a full baseline.
    directories = ("maps/Grundorf", "maps/Berlin-Spandau", "Vehicles", "Sceneryobjects",
                   "Splines", "Texture", "Fonts", "Humans", "Weather", "Trains", "Money",
                   "TicketPacks", "Scripts")

    def entry(path):
        nonlocal count
        st = path.lstat()
        link = os.readlink(path) if path.is_symlink() else ""
        record = (path.relative_to(root).as_posix(), st.st_size, st.st_mtime_ns, link)
        sha.update(json.dumps(record, ensure_ascii=True).encode("ascii") + b"\n")
        count += 1

    def walk_error(error):
        raise error

    for name in directories:
        folder = root / name
        if not folder.is_dir():
            continue
        for current, dirs, files in os.walk(folder, followlinks=False, onerror=walk_error):
            dirs.sort()
            files.sort()
            for child in dirs:
                path = Path(current) / child
                if path.is_symlink():
                    entry(path)
            for child in files:
                entry(Path(current) / child)
    for name in ("envir.cfg",):
        path = root / name
        if path.is_file():
            entry(path)
    return {"scheme": "asset-path-size-mtime-v1", "files": count, "sha256": sha.hexdigest()}


def reference_render_flags(help_text):
    # These defaults define existing capture and benchmark workloads. Older
    # preserved executables may predate individual mirror controls.
    flags = ["--range", "500"]
    for switch, value in (("--mirror-interval", "1"), ("--mirror-fps", "0")):
        if switch in help_text:
            flags.extend([switch, value])
    if "--no-stagger-mirrors" in help_text:
        flags.append("--no-stagger-mirrors")
    if "--player-script-hz" in help_text:
        flags.extend(["--player-script-hz", "50"])
    elif "--player-script-interval" in help_text:
        flags.extend(["--player-script-interval", "1"])
    return flags


def map_optimization_flags(mode):
    if mode == "off":
        return []
    flags = ["--persistent-commands", "--spatial-culling", "--ordered-instances",
             "--mirror-hierarchy", "--tile-lookahead", "--terrain-cache", "--traffic-bounds"]
    if mode == "all":
        flags.append("--gpu-commands")
    return flags


def driving_flags():
    # Use a frame-based schedule so slower runs do identical reflected work.
    return ["--range", "500", "--mirror-interval", "2", "--mirror-fps", "0",
            "--stagger-mirrors", "--player-script-hz", "60", "--driving-aids",
            "--cars", "100", "--walkers", "100"]


def frame_budgets(samples):
    """Count host frames above each time budget and consecutive overruns."""
    durations = [float(row["frame_ms"]) for row in samples]
    budgets = {}
    for hz in (60, 120, 240):
        limit = 1000 / hz
        count = longest = consecutive = 0
        for duration in durations:
            if duration > limit:
                count += 1
                consecutive += 1
                longest = max(longest, consecutive)
            else:
                consecutive = 0
        budgets[str(hz)] = {"over": count, "longest_run": longest}
    return budgets


def sample_summary(samples, driving=False, audio=False):
    """Report the GPU and its corresponding host samples without shifting late queries."""
    check(samples, "Empty benchmark")

    def distribution(rows, field):
        values = sorted(float(sample[field]) for sample in rows)
        check(all(math.isfinite(v) and v >= 0 for v in values), f"Invalid {field}")
        return {"samples": len(values), "median": statistics.median(values),
                "p95": values[math.ceil(len(values)*.95)-1],
                "p99": values[math.ceil(len(values)*.99)-1], "max": values[-1]}

    result = {field: distribution(samples, field) for field in
              ("frame_ms", "simulation_ms", "scene_ms", "render_ms", "triangles", "calls")}
    for field in ("audio_ms", "ui_ms", "present_ms", "mirrors", "mirror_triangles", "overlays"):
        if all(sample.get(field) for sample in samples):
            result[field] = distribution(samples, field)
    if audio:
        check("audio_ms" in result, "Requested audio stage was not measured on every sample")
    timed = [row for row in samples if row.get("graphics_ms")]
    if timed:
        result["graphics_ms"] = distribution(timed, "graphics_ms")
        result["paired_frame_ms"] = distribution(timed, "frame_ms")
    # Derive durations on the same row. Subtracting percentiles would mix
    # unrelated frames. This includes audio, UI and present when enabled.
    # Preserve the CSV's six decimal places, particularly at exactly 1 ms.
    after = [{"time": round(float(row["frame_ms"]) - float(row["simulation_ms"]), 6)}
             for row in samples]
    result["after_simulation_ms"] = distribution(after, "time")
    result["after_simulation_under_1ms"] = sum(row["time"] < 1 for row in after)
    if "present_ms" in result:
        # Present can absorb queue backpressure. Separate it for diagnosis
        # while keeping the full host frame and drained throughput as gates.
        submission = [{"host": round(float(row["frame_ms"]) - float(row["present_ms"]), 6),
                       "scene": round(post["time"] - float(row["present_ms"]), 6)}
                      for row, post in zip(samples, after)]
        result["before_present_ms"] = distribution(submission, "host")
        result["scene_to_submit_ms"] = distribution(submission, "scene")
        if timed:
            paired = [elapsed for row, elapsed in zip(samples, submission) if row.get("graphics_ms")]
            result["paired_before_present_ms"] = distribution(paired, "host")
    longest = consecutive = 0
    for row in samples:
        consecutive = consecutive + 1 if float(row["frame_ms"]) >= 1 else 0
        longest = max(longest, consecutive)
    result["longest_run_at_least_1ms"] = longest
    result["frame_budgets"] = frame_budgets(samples)
    stages = ("simulation_ms", "scene_ms", "audio_ms", "ui_ms", "render_ms", "present_ms")
    result["slowest_frames"] = []
    for ordinal, row in heapq.nlargest(5, enumerate(samples, 1), key=lambda item: float(item[1]["frame_ms"])):
        measurements = {name: float(row[name]) for name in stages if row.get(name)}
        result["slowest_frames"].append({
            "sample": int(row.get("sample", ordinal)),
            **{name: int(row[name]) for name in ("tick", "mirrors", "triangles", "mirror_triangles")
               if name in row},
            "frame_ms": float(row["frame_ms"]),
            "graphics_ms": float(row["graphics_ms"]) if row.get("graphics_ms") else None,
            "largest_host_stage": max(measurements, key=measurements.get), **measurements})
    if all("tick" in row for row in samples):
        # There is no CSV sample immediately before the first measured frame.
        same, advanced, workloads = [], [], {}
        for previous, row in zip(samples, samples[1:]):
            delta = int(row["tick"]) - int(previous["tick"])
            check(delta >= 0, "Simulation tick went backwards")
            (advanced if delta else same).append(row)
            if "mirrors" in row:
                workloads.setdefault((delta, int(row["mirrors"])), []).append(row)
        for key, rows in (("same_tick_frame_ms", same), ("advancing_frame_ms", advanced)):
            if rows:
                result[key] = distribution(rows, "frame_ms")
        # Group frames with identical tick and reflection cadence. A fast
        # skipped view must not conceal a costly simulation or mirror update.
        result["cadence"] = [
            {"steps": steps, "mirrors": mirrors, "frame_ms": distribution(rows, "frame_ms"),
             "under_1ms": sum(float(row["frame_ms"]) < 1 for row in rows)}
            for (steps, mirrors), rows in sorted(workloads.items())
        ]
    if driving:
        check("ui_ms" in result and all(int(row["overlays"]) > 0 for row in samples),
              "Driving aids did not render on every sample")
        check("mirror_triangles" in result and result["mirror_triangles"]["max"] > 0,
              "No measured mirror workload")
    result["frames_under_1ms"] = sum(float(row["frame_ms"]) < 1 for row in samples)
    return result


def check_streaming(log, trace, frames):
    """Ensure a final image followed the entire requested sequence."""
    rendered = re.search(r"^rendered_frames=(\d+)$", log, re.MULTILINE)
    check(rendered and int(rendered[1]) == frames, "Missing intermediate renders")
    with trace.open(encoding="utf-8", newline="") as stream:
        count = 0
        for count, row in enumerate(csv.DictReader(stream), 1):
            check(int(row["tick"]) == count - 1, f"Unexpected simulation tick at row {count}")
        check(count == frames, "Wrong number of simulation ticks")
    return {"rendered_frames": frames, "trace_sha256": digest(trace)}


def run_cases(args, cases, output, benchmark=False):
    output.mkdir(parents=True, exist_ok=False)
    env = environment(output, args.renderer)
    driving = benchmark and args.suite == "driving"
    reference_flags = (driving_flags() if driving or args.suite == "streaming" else
                       reference_render_flags(required([args.binary, "--help"], env=env).stdout))
    optimization_flags = map_optimization_flags(args.map_optimizations)
    lod_quality = getattr(args, "scenery_lod", 0)
    if lod_quality:
        optimization_flags += ["--scenery-lod", str(lod_quality)]
    metadata = {"binary": str(args.binary), "sha256": digest(args.binary),
                "game_dir": str(args.game_dir), "renderer": args.renderer,
                "cases": cases, "reference_flags": reference_flags,
                "map_optimization_flags": optimization_flags,
                "scenery_lod": lod_quality,
                "size": args.size, "samples": args.samples,
                "warmup": args.warmup, "platform": platform.platform(), "machine": platform.machine(),
                "processor": platform.processor(), "logical_cpus": os.cpu_count(),
                "submission_override": env.get("OPENBUS_VULKAN_INDIRECT"),
                "mesh_optimization": env.get("OPENBUS_MESHOPT", "vanilla")}
    if any("control" in case for case in cases):
        metadata["content_signature"] = content_signature(args.game_dir)
    write_json(output / "manifest.json", metadata)
    rows = []
    for case in cases:
        name = case["id"]
        command = [args.binary, "--game-dir", args.game_dir, "--seed", "17",
                   "--size", args.size, *([] if case.get("audio") else ["--no-audio"]), "--no-vsync",
                   "--controls", "none", *reference_flags, *optimization_flags, *case["args"]]
        if benchmark:
            command += ["--headless" if case.get("cpu") else "--hidden",
                        "--benchmark", args.samples, "--warmup", args.warmup,
                        "--benchmark-csv", output / (name + ".csv"),
                        "--benchmark-report", output / (name + ".svg")]
        else:
            command += ["--hidden", "--frames", case.get("frames", 2),
                        "--capture", output / (name + ".png"),
                        "--scene-report", output / (name + ".json")]
            if args.suite == "streaming":
                command += ["--trace", output / (name + ".csv")]
        try:
            result = execute(command, env=env, timeout=args.timeout)
            log = result.stdout + "\n" + result.stderr
            (output / (name + ".log")).write_text(log, encoding="utf-8")
            artifact = output / (name + (".csv" if benchmark else ".png"))
            if result.returncode or not artifact.is_file():
                raise RuntimeError(f"exit {result.returncode}, artifact exists={artifact.is_file()}")
            row = {"id": name, "status": "pass", "sha256": digest(artifact)}
            if not benchmark or not case.get("cpu"):
                row.update(graphics_details(log))
            if "layer" in case:
                row.update(scene_checks(case, output / (name + ".json")))
            for metric, minimum in case.get("expect_min", {}).items():
                match = re.search(r"\b" + re.escape(metric) + r"=(\d+)\b", log)
                if not match or int(match[1]) < minimum:
                    raise ValueError(f"Expected {metric} >= {minimum}")
                row[metric] = int(match[1])
            if benchmark:
                with artifact.open(encoding="utf-8", newline="") as stream:
                    samples = list(csv.DictReader(stream))
                if len(samples) != args.samples:
                    raise ValueError("Wrong benchmark sample count")
                row.update(sample_summary(samples, driving, case.get("audio", False)))
                row.update(throughput(log))
            else:
                row["scene_sha256"] = digest(output / (name + ".json"))
                if args.suite == "streaming":
                    row.update(check_streaming(log, output / (name + ".csv"), case["frames"]))
                if "ride" in case:
                    row["wheels"] = driving_checks.wheel_metrics(case, read_json(output / (name + ".json")))
                if "--capture-initial" in case["args"]:
                    row["tick"] = read_json(output / (name + ".json"))["tick"]
                    check(row["tick"] == 0, "Expected initial capture before the first tick")
                from PIL import Image
                with Image.open(artifact) as image:
                    image.load()
                    if image.size != tuple(map(int, args.size.split("x"))):
                        raise ValueError(f"Wrong capture dimensions {image.size}")
                    if all(lo == hi for lo, hi in image.convert("RGB").getextrema()):
                        raise ValueError("Uniform capture")
            print(f"{name}: pass", flush=True)
        except (RuntimeError, ValueError, OSError, KeyError, TypeError, subprocess.TimeoutExpired) as error:
            row = {"id": name, "status": "error", "error": str(error)}
            print(f"{name}: {error}", flush=True)
        rows.append(row)
        write_json(output / "results.json", rows)
    if not all(row["status"] == "pass" for row in rows):
        raise RuntimeError(f"Failed scenarios in {output / 'results.json'}")
    results = {row["id"]: row for row in rows}
    rides = []
    for case in cases:
        if "active_hud" in case:
            comparison = driving_checks.hud_difference(output, case, results)
            write_json(output / (case["id"] + "-comparison.json"), comparison)
            driving_checks.check_hud_delta(**comparison)
        if case.get("variant") == "full" and "ride" in case:
            comparison = driving_checks.compare_ride(output, case, results)
            write_json(output / (case["ride"] + "-comparison.json"), comparison)
            rides.append((case, comparison))
    if rides:
        (output / "ride.html").write_text(ride_report.document(rides), encoding="utf-8")
    if any("control" in case for case in cases):
        effect_masks(output, cases)
        check(content_signature(args.game_dir) == metadata["content_signature"], "Content changed during capture")
    (output / "complete").touch()


def compare(args, cases):
    from PIL import Image, ImageChops
    baseline, actual = args.baseline.resolve(), args.output.resolve()
    if not (baseline / "complete").is_file():
        raise ValueError("Baseline is incomplete")
    metadata = read_json(baseline / "manifest.json")
    if (metadata["size"], metadata["game_dir"]) != (args.size, str(args.game_dir)):
        raise ValueError("Baseline capture size or content root differs")
    if metadata["renderer"] != args.renderer and not args.allow_device_change:
        raise ValueError("Baseline renderer differs")
    if args.suite == "streaming":
        check(metadata.get("reference_flags") == driving_flags(), "Driving flags differ from baseline")
    by_id = {case["id"]: case for case in metadata["cases"]}
    for case in cases:
        if by_id.get(case["id"]) != case:
            raise ValueError(f"Baseline scenario differs: {case['id']}")
    old_rows = {row["id"]: row for row in read_json(baseline / "results.json")}
    hashes = {name: row["sha256"] for name, row in old_rows.items()}
    for case in cases:
        name = case["id"]
        if digest(baseline / (name + ".png")) != hashes[name]:
            raise ValueError(f"Baseline image changed: {name}")
        row = old_rows[name]
        if "workload" not in row:
            # Older references already contain the command log. Recover its
            # diagnostics in memory without writing to the reference.
            logged = graphics_details((baseline / (name + ".log")).read_text(encoding="utf-8"))
            row.setdefault("device", logged["device"])
            row["workload"] = logged["workload"]
        if "scene_sha256" in row:
            check(digest(baseline / (name + ".json")) == row["scene_sha256"], f"Baseline scene changed: {name}")
        if args.suite == "streaming":
            check(row.get("rendered_frames") == case["frames"], f"Baseline render count differs: {name}")
            check(digest(baseline / (name + ".csv")) == row["trace_sha256"], f"Baseline trace changed: {name}")
    paired = any("control" in case for case in cases)
    if paired:
        check(metadata.get("content_signature") == content_signature(args.game_dir), "Installed asset inventory differs")
        effects = {row["id"]: row for row in read_json(baseline / "effects.json")}
        for case in cases:
            if "control" in case:
                name = case["id"]
                check(digest(baseline / (name + "-mask.png")) == effects[name]["mask_sha256"], f"Baseline mask changed: {name}")
        check((metadata.get("platform"), metadata.get("machine")) == (platform.platform(), platform.machine()), "Baseline platform differs")
        check(all("scene_sha256" in old_rows[case["id"]] for case in cases), "Missing baseline scene checksum")
    run_cases(args, cases, actual)
    new_rows = {row["id"]: row for row in read_json(actual / "results.json")}
    results = []
    cards = []
    for case in cases:
        name = case["id"]
        with Image.open(baseline / (name + ".png")) as old, Image.open(actual / (name + ".png")) as new:
            difference = ImageChops.difference(old.convert("RGB"), new.convert("RGB"))
            pixels = list(difference.get_flattened_data() if hasattr(difference, "get_flattened_data") else difference.getdata())
            changed = sum(max(pixel) > args.pixel_delta for pixel in pixels)/len(pixels)
            mean = sum(sum(pixel) for pixel in pixels)/(len(pixels)*3)
            difference.point(lambda channel: min(255, channel*4)).save(actual / (name+"-diff.png"))
        passed = changed <= args.changed_fraction and mean <= args.mean_delta
        previous, current = old_rows[name], new_rows[name]
        details = {"device_match": previous["device"] == current["device"],
                   "scene_counts_match": previous["workload"] == current["workload"]}
        if not args.allow_device_change:
            check(details["device_match"], f"Graphics device differs: {name}")
        if args.suite == "streaming":
            details["trace_match"] = previous["trace_sha256"] == current["trace_sha256"]
            details["scene_match"] = previous["scene_sha256"] == current["scene_sha256"]
            passed = passed and details["trace_match"] and details["scene_match"]
        if paired:
            keys = ("layer_source", "layer_kept", "visible", "culled", "opaque", "transparent", "triangles")
            details["scene_counts_match"] &= all(previous[k] == current[k] for k in keys)
            if "control" in case:
                details.update(compare_effect(baseline, actual, name, args.pixel_delta))
                passed = passed and details["mask_iou"] >= .97 and details["subject_changed_fraction"] <= .01
        passed = passed and details["scene_counts_match"]
        results.append({"id": name, "pass": passed, "changed_fraction": changed, "mean_delta": mean, **details})
        # Embed relative paths to local baseline and candidate images.
        image = baseline / (name + ".png")
        try:
            reference = Path(os.path.relpath(image, actual)).as_posix()
        except ValueError:  # Windows references may live on a different drive.
            reference = image.as_uri()
        reference = html.escape(reference)
        cards.append(f'<section><h2>{name} — {"PASS" if passed else "FAIL"}</h2>'
                     f'<p>{changed:.4%} changed pixels, mean delta {mean:.4f} {html.escape(str(details))}</p>'
                     f'<div><figure><img src="{reference}"><figcaption>Baseline</figcaption></figure>'
                     f'<figure><img src="{name}.png"><figcaption>Candidate</figcaption></figure>'
                     f'<figure><img src="{name}-diff.png"><figcaption>Difference ×4</figcaption></figure></div></section>')
    write_json(actual / "comparison.json", results)
    (actual / "report.html").write_text('<!doctype html><meta charset="utf-8"><title>OpenBus visual comparison</title>'
        '<style>body{font:16px system-ui;margin:24px;color:#222}section{border-top:1px solid #ddd}section div{display:flex;gap:12px}figure{margin:0;flex:1}img{width:100%}</style>'
        '<h1>OpenBus visual comparison</h1>' + "".join(cards), encoding="utf-8")
    if not all(row["pass"] for row in results):
        raise RuntimeError(f"Visual regressions: {actual / 'report.html'}")


def run_routes(args, cases):
    """Compare three driving configurations in separate, private profiles."""
    output = args.output
    output.mkdir(parents=True, exist_ok=False)
    options = ["--verify-trip", "--map", "Berlin-Spandau", "--match-trip",
               "--seed", "1", "--collisions", "--no-audio"]
    write_json(output / "manifest.json", {"binary": str(args.binary), "sha256": digest(args.binary),
                                        "options": options, "modes": route_checks.MODES, "cases": cases})
    results = []
    for case in cases:
        name = case["id"]
        row = {"id": name, "title": case["title"], "status": "review"}
        audits = {}
        try:
            for mode, flags in route_checks.MODES.items():
                stem = name + "-" + mode
                path = output / (stem + ".json")
                cmd = [args.binary, "--game-dir", args.game_dir, *options, *case["args"],
                       "--route-audit", path, *flags]
                result = execute(cmd, env=environment(output / stem, "headless"), timeout=285)
                (output / (stem + ".log")).write_text(result.stdout + "\n" + result.stderr, encoding="utf-8")
                check(result.returncode == 0, f"{mode} service failed, see {stem}.log")
                audits[mode] = read_json(path)
            row.update(route_checks.compare(case, **audits))
            row["status"] = "pass"
        except (RuntimeError, KeyError, ValueError, TypeError, OSError, subprocess.TimeoutExpired) as error:
            row["error"] = str(error)
        results.append(row)
        print(name, row["status"], row.get("error", ""), flush=True)
        write_json(output / "results.json", results)
    (output / "routes.html").write_text(route_checks.document(results), encoding="utf-8")
    check(all(r["status"] == "pass" for r in results), "Service differences need review in routes.html")


def mutation(args):
    from mutation_runner import run_mutations
    run_mutations(args, ROOT)


def throughput(log):
    """Account for GPU work that completes after the final timed frame."""
    line = re.search(r"^benchmark_frames=.+$", log, re.M)
    check(line, "Missing benchmark summary")
    fields = dict(item.split("=", 1) for item in line[0].split())
    check(fields.get("synchronized") == "1", "Benchmark did not wait for GPU completion")
    stats = {key: float(fields[key]) for key in ("throughput_fps", "wall_ms", "final_drain_ms")}
    check(all(math.isfinite(v) and v >= 0 for v in stats.values()) and
          stats["wall_ms"] > 0 and stats["throughput_fps"] > 0, "Invalid benchmark summary")
    return stats


def benchmark_compare(args):
    before, after = args.baseline.resolve(), args.candidate.resolve()
    for path in (before, after):
        if not (path / "complete").is_file():
            raise ValueError(f"Incomplete benchmark: {path}")
    old_meta, new_meta = (read_json(path / "manifest.json") for path in (before, after))
    for field in ("game_dir", "renderer", "cases", "size", "samples", "warmup",
                  "platform", "machine", "processor", "logical_cpus", "reference_flags"):
        if field in old_meta and field in new_meta and old_meta[field] != new_meta[field]:
            raise ValueError(f"Benchmark settings differ: {field}")
    old_rows = {row["id"]: row for row in read_json(before / "results.json")}
    new_rows = {row["id"]: row for row in read_json(after / "results.json")}
    comparisons = []
    for case in old_meta["cases"]:
        name = case["id"]
        old, new = old_rows[name], new_rows[name]
        check(old.get("device") == new.get("device"), f"Different graphics devices for {name}")
        for directory, row in ((before, old), (after, new)):
            if digest(directory / (name + ".csv")) != row["sha256"]:
                raise ValueError(f"Benchmark CSV changed: {name}")
            # Reconstruct newer measures without modifying an older baseline.
            if ("after_simulation_ms" not in row or "before_present_ms" not in row
                    or "frame_budgets" not in row or "max" not in row.get("frame_ms", {})):
                with (directory / (name + ".csv")).open(encoding="utf-8", newline="") as stream:
                    row.update(sample_summary(list(csv.DictReader(stream))))
            if "throughput_fps" not in row:
                row.update(throughput((directory / (name + ".log")).read_text(encoding="utf-8")))
        # Native count comparison uses all sampled frames, including tick and draw counts.
        counts = execute([args.binary.resolve(), "--compare-frames",
                          before / (name + ".csv"), after / (name + ".csv")])
        if counts.returncode not in (0, 2):
            raise RuntimeError(counts.stdout + counts.stderr)
        timings = {}
        for field in ("frame_ms", "after_simulation_ms", "before_present_ms",
                      "scene_to_submit_ms", "paired_before_present_ms",
                      "simulation_ms", "scene_ms", "audio_ms", "ui_ms", "render_ms",
                      "present_ms", "graphics_ms", "paired_frame_ms", "same_tick_frame_ms",
                      "advancing_frame_ms"):
            if field not in old or field not in new:
                continue
            timings[field] = {}
            for statistic in ("median", "p95", "p99", "max"):
                if statistic not in old[field] or statistic not in new[field]:
                    continue
                a, b = old[field][statistic], new[field][statistic]
                timings[field][statistic] = {"baseline": a, "candidate": b,
                    "percent_change": 100 * (b-a)/a if a else None}
        ratio = timings["frame_ms"]["p95"]["percent_change"]
        a, b = old["throughput_fps"], new["throughput_fps"]
        timings["throughput_fps"] = {"baseline": a, "candidate": b, "percent_change": 100 * (b-a)/a}
        for key in ("frames_under_1ms", "after_simulation_under_1ms",
                    "longest_run_at_least_1ms", "frame_budgets"):
            timings[key] = {"baseline": old[key], "candidate": new[key]}
        passed = counts.returncode == 0 and ratio is not None and ratio <= args.max_regression
        comparisons.append({"id": name, "pass": passed, "counts_match": counts.returncode == 0,
                            "timings": timings})
        print(f"{name}: {'pass' if passed else 'review'} p95 change {ratio}")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("x", encoding="utf-8") as stream:
        json.dump(comparisons, stream, indent=2)
    if not all(row["pass"] for row in comparisons):
        raise RuntimeError("Benchmark workload or frame-time regression")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="mode", required=True)
    data = sub.add_parser("data")
    data.add_argument("--core", type=Path, required=True)
    routes = sub.add_parser("routes", help="Compare Berlin services with Vanilla, fitted junctions and predictive AUTO")
    routes.set_defaults(suite="routes")
    routes.add_argument("--binary", type=Path, required=True)
    routes.add_argument("--game-dir", type=Path, required=True)
    routes.add_argument("--output", type=Path, required=True)
    routes.add_argument("--case", action="append", help="Filter route ids by regular expression")
    mut = sub.add_parser("mutation")
    mut.add_argument("--output", type=Path)
    mut.add_argument("--jobs", type=int, default=4)
    mut.add_argument("--preset", help="Configure the isolated build with a CMake toolchain preset")
    mut.add_argument("--cmake-arg", action="append", default=[],
                     help="Extra CMake configure argument, e.g. --cmake-arg=-DNAME=VALUE")
    mut.add_argument("--suite", choices=("core", "render", "systems", "desktop", "all"), default="core")
    mut.add_argument("--case", action="append", help="Select mutation IDs or domains by regex")
    mut.add_argument("--list", action="store_true", help="List selected mutations without building")
    mut.add_argument("--build-timeout", type=int, default=600)
    mut.add_argument("--test-timeout", type=int, default=180)
    bc = sub.add_parser("benchmark-compare")
    bc.add_argument("--binary", type=Path, required=True)
    bc.add_argument("--baseline", type=Path, required=True)
    bc.add_argument("--candidate", type=Path, required=True)
    bc.add_argument("--output", type=Path, required=True)
    bc.add_argument("--max-regression", type=float, default=10)
    for mode in ("baseline", "compare", "benchmark"):
        p = sub.add_parser(mode)
        p.add_argument("--binary", type=Path, required=True)
        p.add_argument("--game-dir", type=Path, required=True)
        p.add_argument("--output", type=Path, required=True)
        p.add_argument("--case", action="append")
        p.add_argument("--situation-dir", type=Path,
                       help="Use saved situations from this directory inside the game root")
        if mode != "benchmark":
            p.add_argument("--suite", choices=("visual", "extended", "views", "maps", "ride", "streaming"),
                           default="visual")
        else:
            p.add_argument("--suite", choices=("benchmark", "driving"), default="benchmark")
        p.add_argument("--map-optimizations", choices=("off", "cpu", "all"), default="off",
                       help="Enable map options with CPU or GPU draw assembly")
        p.add_argument("--scenery-lod", type=int, choices=range(4), default=0,
                       help="Generated scenery level of detail quality (0 = Vanilla)")
        p.add_argument("--size", default="640x360")
        p.add_argument("--renderer", choices=("software", "hardware"), default="hardware" if os.name == "nt" else "software")
        p.add_argument("--timeout", type=int, default=180)
        p.add_argument("--samples", type=int, default=30)
        p.add_argument("--warmup", type=int, default=8)
        if mode == "compare":
            p.add_argument("--baseline", type=Path, required=True)
            p.add_argument("--pixel-delta", type=int)
            p.add_argument("--changed-fraction", type=float)
            p.add_argument("--mean-delta", type=float)
            p.add_argument("--allow-device-change", action="store_true",
                           help="deliberately compare across graphics devices or providers on the same platform")
    args = parser.parse_args()
    if args.mode == "benchmark" and not 1 <= args.timeout <= 300:
        parser.error("Per-run benchmark timeout must be between 1 and 300 seconds")
    if args.mode == "compare":
        strict = args.suite in ("views", "ride", "streaming")
        for name, default in (("pixel_delta", 8), ("changed_fraction", .005), ("mean_delta", .25)):
            if getattr(args, name) is None:
                setattr(args, name, 0 if strict else default)
        if not (0 <= args.pixel_delta <= 255 and 0 <= args.changed_fraction <= 1 and 0 <= args.mean_delta <= 255):
            parser.error("Image comparison tolerances are out of range")
    if args.mode == "data":
        data_tests(args.core.resolve())
    elif args.mode == "mutation":
        mutation(args)
    elif args.mode == "benchmark-compare":
        benchmark_compare(args)
    else:
        args.binary = args.binary.resolve()
        args.game_dir = args.game_dir.resolve()
        args.output = args.output.resolve()
        if args.output.is_relative_to(args.game_dir):
            parser.error("Output must be outside installed game content")
        cases = selected(args, args.suite)
        if args.mode == "routes":
            run_routes(args, cases)
        elif args.mode == "compare":
            compare(args, cases)
        else:
            run_cases(args, cases, args.output, args.mode == "benchmark")


if __name__ == "__main__":
    main()
