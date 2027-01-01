"""A tiny independently authored timetable project for the installed host checks."""
from pathlib import Path
import re
import shutil


def project(out, name, date="base", start=405):
    # Use the installed directed trips without copying any installed timetable.
    line = (f"[userallowed]\n[priority]\n1\n[newtour]\nPractice\nBusses\n799\n"
            f"[addtrip]\n76_BH-Kk\n0\n{start}\n[addtrip]\n76_Kk-BH\n0\n{start+15}\n")
    name_on_disk = "Training.ttl"
    header = f'OMSI_NATIVE_TIMETABLE 1\nmap "Grundorf"\nchrono {date}\n'
    # Compatibility test for the revision in native/timetable/files.cpp.
    value = 14695981039346656037
    for field in (header, name_on_disk, line):
        data = field.encode("utf-8")
        for octet in len(data).to_bytes(8, "little") + data:
            value = ((value ^ octet)*1099511628211) % (1 << 64)
    rev = f"{value:016x}"
    path = out / (name+".omt")
    folder = path.with_name(path.name+".data") / rev / "TTData"
    folder.mkdir(parents=True)
    (folder / name_on_disk).write_bytes(line.encode())
    path.write_bytes((header+"revision "+rev+"\n").encode())
    return path, rev, folder / name_on_disk


def test_timetable_overlay(run, metrics, out, require):
    path, revision, line = project(out, "training")
    args = ["--timetable-project", path, "--schedule", "Training.ttl", "--match-trip"]
    listed = run("--timetable-project", path, "--list-lines")
    require("Training\tyes\t" in listed and "76\tyes\t" in listed, "merged line catalog")
    before = path.read_bytes(), line.read_bytes()
    run("--headless", *args, "--frames", 1, "--trace", line, status=1)
    run("--headless", *args, "--frames", 1, "--trace", path, status=1)
    require(before == (path.read_bytes(), line.read_bytes()), "timetable inputs overwritten")
    run("--headless", *args, "--chrono", "--frames", 1, status=1)
    run("--headless", *args, "--map", "OtherMap", "--frames", 1, status=1)
    first, direct, continued = [out/(x+".omsi") for x in ["training", "one", "two"]]
    metrics(run("--headless", *args, "--frames", 25, "--save", first),
            timetable_project=revision, local_time="06:45:00", unhandled=0)
    saved = first.read_text()
    require("\n@timetable "+revision+"\n" in saved and '"Training.ttl"' in saved, "project checkpoint")
    require(str(out) not in saved and ".omt.data" not in saved, "absolute external project path in save")
    metrics(run("--headless", *args, "--frames", 100, "--save", direct),
            timetable_project=revision, local_time="06:45:02", unhandled=0)
    run("--headless", "--resume", first, status=1)
    relocated = out / "relocated.omt"
    shutil.copyfile(path, relocated)
    shutil.copytree(Path(str(path)+".data"), Path(str(relocated)+".data"))
    run("--headless", "--timetable-project", relocated, "--resume", first, "--frames", 75,
        "--save", continued)
    require(direct.read_bytes() == continued.read_bytes(), "relocated timetable replay diverged")
    new, _, _ = project(out, "changed", start=406)
    run("--headless", "--timetable-project", new, "--resume", first, status=1)
    dated, revision, _ = project(out, "dated", date="19910823")
    metrics(run("--headless", "--timetable-project", dated, "--schedule", "none", "--frames", 1),
            timetable_project=revision, date="1991-08-23")
    run("--headless", "--timetable-project", dated, "--base-timetable", "--frames", 1, status=1)
    run("--headless", "--timetable-project", dated, "--date", "1991-08-24", "--frames", 1, status=1)
    malformed = out / "invalid-project.omsi"
    malformed.write_text(re.sub(r"@timetable \w+", "@timetable ../../missing", saved))
    run("--headless", "--timetable-project", path, "--resume", malformed, status=1)
    line.write_bytes(line.read_bytes()+b"\n")
    run("--headless", *args, "--frames", 1, status=1)
    print("Added timetable line, date selection, output protection, relocation and revision checks passed", flush=True)
    return relocated
