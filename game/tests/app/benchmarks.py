"""Optional content-backed timing and renderer checks."""
import csv
import math
from xml.etree import ElementTree


def test_benchmarks(run, metrics, require, out, desktop):
    options = ["--benchmark", 4, "--warmup", 2, "--benchmark-step", 2, "--camera", "cab",
               "--size", "640x360", "--no-traffic", "--autodrive", "--no-audio",
               "--mirror-interval", 1, "--mirror-fps", 0]

    def measure(mode):
        cadence = out / f"{mode}-cadence.csv"
        metrics(run(f"--{mode}", "--benchmark", 8, "--warmup", 3,
                    "--benchmark-hz", 120, "--no-audio", "--benchmark-csv", cadence),
                benchmark_frames=8, warmup=3, display_hz=120, ticks=4)
        with cadence.open() as f:
            require([int(r["tick"]) for r in csv.DictReader(f)] ==
                    [i*50//120 for i in range(4, 12)], "interpolated warmup phase")
        data, plot = (out / f"{mode}.{ext}" for ext in ("csv", "svg"))
        saved = out / f"{mode}.omsi"
        result = run(f"--{mode}", *options, "--benchmark-csv", data,
                     "--benchmark-report", plot, "--save", saved)
        metrics(result, benchmark_frames=4, warmup=2, steps=2, ticks=12,
                timing="planner" if mode == "headless" else "desktop")
        with data.open() as f:
            rows = list(csv.DictReader(f))
        require([int(r["tick"]) for r in rows] == [6, 8, 10, 12], "warmup and measured ticks")
        for row in rows:
            require(int(row["calls"]) > 1 and int(row["triangles"]) > 1, "planner counters")
            # Only one D92 mirror panel intersects this cab frustum.
            require(row["mirrors"] == "1" and int(row["mirror_triangles"]) > 0, "visible cab mirror")
            require(not row["audio_ms"] and bool(row["present_ms"]) == (mode == "hidden"), "stage availability")
            if mode == "headless":
                require(not row["graphics_ms"], "no graphics in planning mode")
            for k, v in row.items():
                if k.endswith("_ms") and v:
                    require(math.isfinite(float(v)) and float(v) >= 0, "invalid timing")
            total = sum(float(row[f"{k}_ms"] or 0) for k in
                        ["simulation", "scene", "audio", "ui", "render", "present"])
            require(abs(total - float(row["frame_ms"])) < .000005, "frame timing partition")
        root = ElementTree.parse(plot).getroot()
        report = "".join(root.itertext())
        require(root.tag == "{http://www.w3.org/2000/svg}svg" and
                "P95 FRAME" in report and "OpenBus frame timings" in report, "timing report")
        return data, saved

    baseline, reference = measure("headless")
    metrics(run("--compare-frames", baseline, baseline), frame_counts="matched", differences=0)
    changed = out / "changed.csv"
    lines = baseline.read_text().splitlines()
    row = lines[1].split(",")
    row[2] = "641"
    changed.write_text("\n".join([lines[0], ",".join(row), *lines[2:]]) + "\n")
    metrics(run("--compare-frames", baseline, changed, status=2), frame_counts="different",
            field="width", differences=1)
    for invalid in ("NaN", "-2", "inf", "1e400", "", "2.5tail"):
        row[4] = invalid
        changed.write_text(lines[0] + "\n" + ",".join(row) + "\n")
        run("--compare-frames", baseline, changed, status=1)
    previous = changed.read_bytes()
    run("--headless", *options, "--benchmark-csv", changed, "--trace", changed, status=1)
    require(previous == changed.read_bytes(), "benchmark conflict before trace truncation")
    changed.write_text("other columns\n")
    run("--headless", *options, "--benchmark-csv", changed, status=1)
    require(changed.read_text() == "other columns\n", "benchmark overwrite protection")
    static = out / "static.csv"
    metrics(run("--headless", "--resume", reference, "--benchmark", 2, "--benchmark-step", 0,
                "--warmup", 0, "--benchmark-csv", static), ticks=12, benchmark_frames=2)
    with static.open() as f:
        require([r["tick"] for r in csv.DictReader(f)] == ["12", "12"], "static replay")
    if desktop:
        candidate, rendered = measure("hidden")
        metrics(run("--compare-frames", baseline, candidate), frame_counts="matched", differences=0)
        require(reference.read_bytes() == rendered.read_bytes(), "different journeys in planner and desktop renderer")
        wide = ["--size", "1600x400", "--camera", "cab", "--no-traffic", "--no-audio", "--frames", 1,
                "--mirror-interval", 1, "--mirror-fps", 0]
        planned = metrics(run("--inspect-frame", *wide), mirrors=2)
        drawn = metrics(run("--hidden", *wide), mirrors=2)
        require(int(planned["mirror_triangles"]) > 0 and
                planned["mirror_triangles"] == drawn["mirror_triangles"], "wide cab mirror workload")
    print("Frame measurements, matching draws, static replay, CSV and SVG passed", flush=True)
