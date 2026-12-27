#!/usr/bin/env python3
"""Reproducible visual, data, mutation and performance checks."""
import argparse
import csv
import hashlib
import html
import json
import math
import os
from pathlib import Path
import re
import shutil
import statistics
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent


def read_json(path):
    return json.loads(path.read_text())


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2) + "\n")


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


def data_tests(core):
    cases = read_json(HERE / "data.json")
    for case in cases:
        result = execute([core, *case["args"]])
        if case.get("error"):
            assert result.returncode != 0, case
            continue
        assert result.returncode == 0, result.stderr
        match = re.search(r"^number=(.*)$", result.stdout, re.M)
        if "number" in case:
            assert match and math.isclose(float(match[1]), case["number"], abs_tol=1e-5), (case, result.stdout)
        if "string" in case:
            assert "string=" + json.dumps(case["string"], ensure_ascii=False) in result.stdout, (case, result.stdout)
    # Systematic operand order and signed boundary cases, independent of the VM.
    count = 0
    for a in (-13, -1, 0, 1, 17):
        for b in (-5, 0, 2, 11):
            for op, expected in (("+", a+b), ("-", a-b), ("*", a*b),
                                 ("/", a/b if b else 0), ("<", int(a<b)),
                                 (">=", int(a>=b)), ("=", int(a==b))):
                result = required([core, "eval", f"{a} {b} {op}"])
                value = float(re.search(r"^number=(.*)$", result.stdout, re.M)[1])
                assert math.isclose(value, expected, rel_tol=1e-5, abs_tol=1e-5), (a,b,op,value)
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
                assert math.isclose(float(fields["elevation_m"]), expected, abs_tol=1e-4), (x,z,fields)
                normal = list(map(float, fields["normal"].split()))
                length = math.sqrt(.4**2 + 1 + .6**2)
                assert all(math.isclose(a, b/length, abs_tol=1e-5)
                           for a, b in zip(normal, (-.4, 1, .6))), normal
                count += 1
        for x, z in ((-1,0), (301,0), (0,-1), (0,301)):
            assert execute([core, "map", path, "--tile", 0, 0, "--point", x, z]).returncode != 0
            count += 1
    print(f"Passed {len(cases) + count} data cases")


def selected(args, key):
    cases = read_json(HERE / "scenarios.json")[key]
    if args.case:
        cases = [case for case in cases if any(re.search(pattern, case["id"]) for pattern in args.case)]
    if not cases:
        raise ValueError("No scenarios matched")
    return cases


def environment(output, renderer):
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy",
               
               XDG_CONFIG_HOME=str(output / "config"), XDG_DATA_HOME=str(output / "data"),
               XDG_CACHE_HOME=str(output / "cache"), XDG_STATE_HOME=str(output / "state"))
    if os.name != "nt":
        env.setdefault("SDL_VIDEO_DRIVER", "offscreen")
    if renderer == "software":
        env["LIBGL_ALWAYS_SOFTWARE"] = "1"
    else:
        env.pop("LIBGL_ALWAYS_SOFTWARE", None)
    return env


def run_cases(args, cases, output, benchmark=False):
    output.mkdir(parents=True, exist_ok=False)
    env = environment(output, args.renderer)
    metadata = {"binary": str(args.binary), "sha256": digest(args.binary),
                "game_dir": str(args.game_dir), "renderer": args.renderer,
                "cases": cases, "size": args.size, "samples": args.samples,
                "warmup": args.warmup}
    write_json(output / "manifest.json", metadata)
    rows = []
    for case in cases:
        name = case["id"]
        command = [args.binary, "--game-dir", args.game_dir, "--seed", "17",
                   "--size", args.size, "--no-audio", "--no-vsync",
                   "--controls", "none", *case["args"]]
        if benchmark:
            command += ["--headless" if case.get("cpu") else "--hidden",
                        "--benchmark", args.samples, "--warmup", args.warmup,
                        "--benchmark-csv", output / (name + ".csv"),
                        "--benchmark-report", output / (name + ".svg")]
        else:
            command += ["--hidden", "--frames", case.get("frames", 2),
                        "--capture", output / (name + ".png"),
                        "--scene-report", output / (name + ".json")]
        try:
            result = execute(command, env=env, timeout=args.timeout)
            log = result.stdout + "\n" + result.stderr
            (output / (name + ".log")).write_text(log)
            artifact = output / (name + (".csv" if benchmark else ".png"))
            if result.returncode or not artifact.is_file():
                raise RuntimeError(f"exit {result.returncode}, artifact exists={artifact.is_file()}")
            row = {"id": name, "status": "pass", "sha256": digest(artifact)}
            for metric, minimum in case.get("expect_min", {}).items():
                match = re.search(r"\b" + re.escape(metric) + r"=(\d+)\b", log)
                if not match or int(match[1]) < minimum:
                    raise ValueError(f"Expected {metric} >= {minimum}")
                row[metric] = int(match[1])
            if benchmark:
                with artifact.open() as stream:
                    samples = list(csv.DictReader(stream))
                if len(samples) != args.samples:
                    raise ValueError("Wrong benchmark sample count")
                for field in ("frame_ms", "simulation_ms", "scene_ms", "render_ms", "triangles", "calls"):
                    values = sorted(float(sample[field]) for sample in samples)
                    if not all(math.isfinite(value) and value >= 0 for value in values):
                        raise ValueError(f"Invalid {field}")
                    row[field] = {"median": statistics.median(values),
                                  "p95": values[math.ceil(len(values)*.95)-1]}
            else:
                from PIL import Image
                with Image.open(artifact) as image:
                    image.load()
                    if image.size != tuple(map(int, args.size.split("x"))):
                        raise ValueError(f"Wrong capture dimensions {image.size}")
                    if all(lo == hi for lo, hi in image.convert("RGB").getextrema()):
                        raise ValueError("Uniform capture")
            print(f"{name}: pass", flush=True)
        except (RuntimeError, ValueError, OSError, subprocess.TimeoutExpired) as error:
            row = {"id": name, "status": "error", "error": str(error)}
            print(f"{name}: {error}", flush=True)
        rows.append(row)
        write_json(output / "results.json", rows)
    if not all(row["status"] == "pass" for row in rows):
        raise RuntimeError(f"Failed scenarios in {output / 'results.json'}")
    (output / "complete").touch()


def compare(args, cases):
    from PIL import Image, ImageChops
    baseline, actual = args.baseline.resolve(), args.output.resolve()
    if not (baseline / "complete").is_file():
        raise ValueError("Baseline is incomplete")
    metadata = read_json(baseline / "manifest.json")
    if (metadata["size"], metadata["renderer"], metadata["game_dir"]) != (args.size, args.renderer, str(args.game_dir)):
        raise ValueError("Baseline capture settings or content root differ")
    by_id = {case["id"]: case for case in metadata["cases"]}
    for case in cases:
        if by_id.get(case["id"]) != case:
            raise ValueError(f"Baseline scenario differs: {case['id']}")
    hashes = {row["id"]: row["sha256"] for row in read_json(baseline / "results.json")}
    for case in cases:
        name = case["id"]
        if digest(baseline / (name + ".png")) != hashes[name]:
            raise ValueError(f"Baseline image changed: {name}")
    run_cases(args, cases, actual)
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
        results.append({"id": name, "pass": passed, "changed_fraction": changed, "mean_delta": mean})
        # Embed relative paths to local baseline and candidate images.
        reference = html.escape(os.path.relpath(baseline / (name+".png"), actual))
        cards.append(f'<section><h2>{name} — {"PASS" if passed else "FAIL"}</h2>'
                     f'<p>{changed:.4%} changed pixels, mean delta {mean:.4f}</p>'
                     f'<div><figure><img src="{reference}"><figcaption>Baseline</figcaption></figure>'
                     f'<figure><img src="{name}.png"><figcaption>Candidate</figcaption></figure>'
                     f'<figure><img src="{name}-diff.png"><figcaption>Difference ×4</figcaption></figure></div></section>')
    write_json(actual / "comparison.json", results)
    (actual / "report.html").write_text('<!doctype html><meta charset="utf-8"><title>OpenBus visual comparison</title>'
        '<style>body{font:16px system-ui;margin:24px;color:#222}section{border-top:1px solid #ddd}section div{display:flex;gap:12px}figure{margin:0;flex:1}img{width:100%}</style>'
        '<h1>OpenBus visual comparison</h1>' + "".join(cards))
    if not all(row["pass"] for row in results):
        raise RuntimeError(f"Visual regressions: {actual / 'report.html'}")


def mutation(args):
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    # Copy source and tests into an isolated build tree. Existing source is untouched.
    with tempfile.TemporaryDirectory(prefix="openbus-mutants-") as temp:
        tree = Path(temp) / "source"
        tree.mkdir()
        for name in ("native", "tests", "examples"):
            shutil.copytree(ROOT / name, tree / name, ignore=shutil.ignore_patterns("__pycache__"))
        shutil.copy2(ROOT / "CMakeLists.txt", tree)
        build = Path(temp) / "build"
        required(["cmake", "-S", tree, "-B", build, "-G", "Ninja", "-DOMSI_BUILD_DESKTOP=OFF"], timeout=180)
        command = ["cmake", "--build", build, "--target", "script-test", "omsi-core", "--parallel", args.jobs]
        required(command, timeout=300)
        required([build / ("script-test.exe" if os.name == "nt" else "script-test")])
        data_tests(build / ("omsi-core.exe" if os.name == "nt" else "omsi-core"))
        rows = []
        for name, relative, old, new in read_json(HERE / "mutations.json"):
            source = tree / relative
            original = (ROOT / relative).read_text()
            if original.count(old) != 1:
                rows.append({"id": name, "status": "stale"})
                continue
            source.write_text(original.replace(old, new))
            compilation = execute(command, timeout=300)
            if compilation.returncode:
                status = "build-error"
                log = compilation.stdout + compilation.stderr
            else:
                result = execute([build / ("script-test.exe" if os.name == "nt" else "script-test")])
                status = "killed" if result.returncode else "survived"
                log = result.stdout + result.stderr
                if status == "survived":
                    try:
                        data_tests(build / ("omsi-core.exe" if os.name == "nt" else "omsi-core"))
                    except (AssertionError, RuntimeError) as error:
                        status = "killed"
                        log += str(error)
            source.write_text(original)
            (output / (name + ".log")).write_text(log)
            rows.append({"id": name, "status": status})
            print(f"{name}: {status}", flush=True)
        write_json(output / "results.json", rows)
        if any(row["status"] != "killed" for row in rows):
            raise RuntimeError("Mutation survivors or invalid mutations")


def benchmark_compare(args):
    before, after = args.baseline.resolve(), args.candidate.resolve()
    for path in (before, after):
        if not (path / "complete").is_file():
            raise ValueError(f"Incomplete benchmark: {path}")
    old_meta, new_meta = (read_json(path / "manifest.json") for path in (before, after))
    for field in ("game_dir", "renderer", "cases", "size", "samples", "warmup"):
        if old_meta[field] != new_meta[field]:
            raise ValueError(f"Benchmark settings differ: {field}")
    old_rows = {row["id"]: row for row in read_json(before / "results.json")}
    new_rows = {row["id"]: row for row in read_json(after / "results.json")}
    comparisons = []
    for case in old_meta["cases"]:
        name = case["id"]
        old, new = old_rows[name], new_rows[name]
        for directory, row in ((before, old), (after, new)):
            if digest(directory / (name + ".csv")) != row["sha256"]:
                raise ValueError(f"Benchmark CSV changed: {name}")
        # Native count comparison uses all sampled frames, including tick and draw counts.
        counts = execute([args.binary.resolve(), "--compare-frames",
                          before / (name + ".csv"), after / (name + ".csv")])
        if counts.returncode not in (0, 2):
            raise RuntimeError(counts.stdout + counts.stderr)
        timings = {}
        for field in ("frame_ms", "simulation_ms", "scene_ms", "render_ms"):
            timings[field] = {}
            for statistic in ("median", "p95"):
                a, b = old[field][statistic], new[field][statistic]
                timings[field][statistic] = {"baseline": a, "candidate": b,
                    "percent_change": 100 * (b-a)/a if a else None}
        ratio = timings["frame_ms"]["p95"]["percent_change"]
        passed = counts.returncode == 0 and ratio is not None and ratio <= args.max_regression
        comparisons.append({"id": name, "pass": passed, "counts_match": counts.returncode == 0,
                            "timings": timings})
        print(f"{name}: {'pass' if passed else 'review'} p95 change {ratio}")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("x") as stream:
        json.dump(comparisons, stream, indent=2)
    if not all(row["pass"] for row in comparisons):
        raise RuntimeError("Benchmark workload or frame-time regression")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="mode", required=True)
    data = sub.add_parser("data")
    data.add_argument("--core", type=Path, required=True)
    mut = sub.add_parser("mutation")
    mut.add_argument("--output", type=Path, required=True)
    mut.add_argument("--jobs", type=int, default=4)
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
        if mode != "benchmark":
            p.add_argument("--suite", choices=("visual", "extended"), default="visual")
        p.add_argument("--size", default="640x360")
        p.add_argument("--renderer", choices=("software", "hardware"), default="hardware" if os.name == "nt" else "software")
        p.add_argument("--timeout", type=int, default=180)
        p.add_argument("--samples", type=int, default=30)
        p.add_argument("--warmup", type=int, default=8)
        if mode == "compare":
            p.add_argument("--baseline", type=Path, required=True)
            p.add_argument("--pixel-delta", type=int, default=8)
            p.add_argument("--changed-fraction", type=float, default=.005)
            p.add_argument("--mean-delta", type=float, default=.25)
    args = parser.parse_args()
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
        cases = selected(args, "benchmark" if args.mode == "benchmark" else args.suite)
        if args.mode == "compare":
            compare(args, cases)
        else:
            run_cases(args, cases, args.output, args.mode == "benchmark")


if __name__ == "__main__":
    main()
