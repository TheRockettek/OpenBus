"""Targeted mutation campaigns using a disposable CMake source snapshot."""
import hashlib
import html
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time


def catalog(root, suite):
    folder = root / "tests/quality"
    groups = []
    if suite in ("core", "all"):
        groups.append({"domain": "core", "targets": ["script-test", "script-benchmark", "omsi-core"],
                       "tests": ["script", "script-repeatability", "quality-data"], "desktop": False,
                       "mutations": json.loads((folder / "mutations.json").read_text(encoding="utf-8"))})
    if suite in ("render", "all"):
        groups.append({"domain": "render", "targets": ["plan-test", "plan-benchmark", "display-test"],
                       "tests": ["render-plan", "render-repeatability", "display", "display-direct"], "desktop": True,
                       "mutations": json.loads((folder / "render_mutations.json").read_text(encoding="utf-8"))})
    if suite in ("systems", "desktop", "all"):
        configured = json.loads((folder / "system_mutations.json").read_text(encoding="utf-8"))
        groups.extend(group for group in configured if suite == "all" or
                      bool(group.get("desktop")) == (suite == "desktop"))
    entries = []
    seen = set()
    for group in groups:
        for mutation in group["mutations"]:
            name, file, old, new = mutation[:4]
            platforms = mutation[4] if len(mutation) == 5 else []
            path = Path(file)
            if (not re.fullmatch(r"[a-z0-9-]+", name) or name in seen or
                    path.is_absolute() or ".." in path.parts or not path.parts or path.parts[0] != "native" or
                    not old or old == new or not group["targets"] or not group["tests"]):
                raise ValueError(f"Invalid mutation: {name}")
            seen.add(name)
            entries.append({"id": name, "domain": group["domain"], "file": file,
                            "old": old, "new": new, "targets": group["targets"],
                            "tests": group["tests"], "desktop": group.get("desktop", False),
                            "platforms": platforms})
    return entries


def select(entries, patterns):
    if not patterns:
        return entries
    chosen = [entry for entry in entries if any(
        re.search(pattern, entry["id"]) or re.search(pattern, entry["domain"]) for pattern in patterns)]
    if not chosen:
        raise ValueError("No mutations matched")
    return chosen


def patch_bytes(original, old, new):
    # Preserve source bytes and accept CRLF checkouts as well as LF.
    old, new = old.encode("utf-8"), new.encode("utf-8")
    if b"\r\n" in original and b"\n" in old and original.count(old) != 1:
        old, new = old.replace(b"\n", b"\r\n"), new.replace(b"\n", b"\r\n")
    return old, new


def snapshot_digest(tree):
    digest = hashlib.sha256()
    for file in sorted(p for p in tree.rglob("*") if p.is_file()):
        name = file.relative_to(tree).as_posix().encode("utf-8")
        digest.update(name + b"\0" + hashlib.sha256(file.read_bytes()).digest())
    return digest.hexdigest()


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def command(argv, cwd, timeout):
    """Return exit code and diagnostics; a timeout is distinct from a test failure."""
    try:
        result = subprocess.run([str(arg) for arg in argv], cwd=cwd, text=True,
                                encoding="utf-8", errors="replace", capture_output=True,
                                timeout=timeout)
        return result.returncode, result.stdout + result.stderr
    except subprocess.TimeoutExpired as error:
        def decode(value):
            return value.decode("utf-8", "replace") if isinstance(value, bytes) else value or ""
        return None, decode(error.stdout) + decode(error.stderr) + f"\nTimed out after {timeout}s\n"
    except OSError as error:
        return -1, str(error)


def test_verdict(code, log):
    failed = re.findall(r"^\s*\d+\s+-\s+(\S+)\s+\(([^)]+)\)\s*$", log, re.M)
    names = [name for name, _ in failed]
    if code is None or any("timeout" in reason.lower() for _, reason in failed):
        return "test-timeout", names
    if (re.search(r"\*\*\*\s*(?:Skipped|Not Run)", log, re.I) or
            any("not run" in reason.lower() or "disabled" in reason.lower() for _, reason in failed)):
        return "test-error", names
    if code == 0:
        return ("survived", []) if "100% tests passed" in log else ("test-error", names)
    if code == 8 and failed:
        return "killed", names
    return "test-error", names


def test_command(build, tests):
    pattern = "^(" + "|".join(re.escape(test) for test in tests) + ")$"
    return ["ctest", "--test-dir", build, "-R", pattern, "--output-on-failure", "--no-tests=error"]


def build_command(build, targets, jobs):
    return ["cmake", "--build", build, "--target", *targets, "--parallel", jobs]


def report(output, entries, rows, state):
    write_json(output / "results.json", rows)
    summaries = {}
    for entry in entries:
        summaries.setdefault(entry["domain"], {"selected": 0})["selected"] += 1
    for row in rows:
        group = summaries[row["domain"]]
        group[row["status"]] = group.get(row["status"], 0) + 1
    counts = {}
    for row in rows:
        counts[row["status"]] = counts.get(row["status"], 0) + 1
    killed, survived = counts.get("killed", 0), counts.get("survived", 0)
    summary = {"state": state, "selected": len(entries), "completed": len(rows),
               "counts": counts, "mutation_score": killed / (killed + survived) if killed + survived else None,
               "domains": summaries}
    write_json(output / "summary.json", summary)
    table = []
    for row in rows:
        name, status = row["id"], row["status"]
        log = f'<a href="{name}.log">{html.escape(name)}</a>' if (output / f"{name}.log").exists() else html.escape(name)
        location = f"{row['file']}:{row.get('line', '?')}"
        table.append(f"<tr><td>{log}</td><td>{html.escape(row['domain'])}</td>"
                     f"<td>{html.escape(location)}</td><td>{html.escape(status)}</td>"
                     f"<td>{html.escape(', '.join(row.get('failed_tests', [])))}</td></tr>")
    domain_rows = "".join(f"<tr><td>{html.escape(name)}</td><td>{data['selected']}</td>"
                          f"<td>{data.get('killed', 0)}</td><td>{data.get('survived', 0)}</td>"
                          f"<td>{sum(v for k,v in data.items() if k not in ('selected','killed','survived'))}</td></tr>"
                          for name, data in summaries.items())
    score = f"{summary['mutation_score']:.1%}" if summary["mutation_score"] is not None else "pending"
    (output / "report.html").write_text(
        '<!doctype html><meta charset="utf-8"><title>OpenBus mutation campaign</title>'
        '<style>body{font:16px system-ui;margin:24px}table{border-collapse:collapse}'
        'td,th{border:1px solid #aaa;padding:5px;text-align:left}</style>'
        f'<h1>Mutation campaign</h1><p>{html.escape(state)}; {len(rows)}/{len(entries)} completed; '
        f'{killed} killed, {survived} survived, score {score} of valid executed mutants.</p><p><a href="summary.json">Summary</a> · '
        '<a href="baseline.log">Baseline log</a> · <a href="restored.log">Restored baseline log</a></p>'
        '<table><thead><tr><th>Domain</th><th>Selected</th><th>Killed</th><th>Survived</th><th>Other outcomes</th></tr></thead><tbody>'
        + domain_rows + '</tbody></table><h2>Individual mutations</h2>'
        '<table><thead><tr><th>Mutation</th><th>Domain</th><th>Source</th><th>Outcome</th>'
        '<th>Failing tests</th></tr></thead><tbody>' + "".join(table) + '</tbody></table>',
        encoding="utf-8")


def run_mutations(args, root):
    entries = select(catalog(root, args.suite), args.case)
    if args.list:
        for entry in entries:
            print(f"{entry['id']:42} {entry['domain']:14} {', '.join(entry['tests'])}" +
                  (f" [{', '.join(entry['platforms'])}]" if entry['platforms'] else ""))
        print(f"{len(entries)} mutations")
        return
    if args.output is None:
        raise ValueError("Mutation runs require --output")
    if args.jobs < 1 or args.build_timeout < 1 or args.test_timeout < 1:
        raise ValueError("Mutation jobs and timeouts must be positive")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    rows = []
    # Snapshot source and tests together; never patch the working tree.
    with tempfile.TemporaryDirectory(prefix="openbus-mutants-") as temp:
        tree, build = Path(temp) / "source", Path(temp) / "build"
        tree.mkdir()
        for name in ("native", "tests", "examples"):
            shutil.copytree(root / name, tree / name, ignore=shutil.ignore_patterns("__pycache__"))
        shutil.copy2(root / "CMakeLists.txt", tree)
        if args.preset:
            shutil.copy2(root / "CMakePresets.json", tree)
        valid = []
        originals = {}
        for entry in entries:
            row = {key: entry[key] for key in ("id", "domain", "file", "tests")}
            if entry["platforms"] and sys.platform not in entry["platforms"]:
                rows.append({**row, "status": "skipped-platform"})
                print(f"{entry['id']}: skipped-platform", flush=True)
                continue
            source = tree / entry["file"]
            original = originals.setdefault(entry["file"], source.read_bytes())
            old, _ = patch_bytes(original, entry["old"], entry["new"])
            count = original.count(old)
            if count != 1:
                rows.append({**row, "status": "stale", "matches": count})
                print(f"{entry['id']}: stale ({count} anchors)", flush=True)
                continue
            entry["line"] = original[:original.index(old)].count(b"\n") + 1
            valid.append(entry)
        write_json(output / "manifest.json", {"suite": args.suite, "mutations": entries,
                   "snapshot_sha256": snapshot_digest(tree), "platform": sys.platform,
                   "source_sha256": {file: hashlib.sha256(data).hexdigest() for file, data in originals.items()}})
        report(output, entries, rows, "preflight")
        if not valid:
            report(output, entries, rows, "no applicable mutations")
            if all(row["status"] == "skipped-platform" for row in rows):
                return
            raise RuntimeError("No valid mutations")
        targets = sorted({target for entry in valid for target in entry["targets"]})
        tests = sorted({test for entry in valid for test in entry["tests"]})
        desktop = any(entry["desktop"] for entry in valid)
        configure = ["cmake", "-S", tree, "-B", build, "-G", "Ninja", "-DBUILD_TESTING=ON",
                     "-DOPENBUS_BUILD_DESKTOP=" + ("ON" if desktop else "OFF")]
        if args.preset:
            configure += ["--preset", args.preset]
        if desktop:
            configure += ["-DOPENBUS_TEST_GRAPHICS=ON"]
        configure += args.cmake_arg
        print(f"Configuring and building {len(targets)} baseline targets", flush=True)
        code, log = command(configure, tree, args.build_timeout)
        if code == 0:
            code, built = command(build_command(build, targets, args.jobs), tree, args.build_timeout)
            log += built
        if code == 0:
            code, listed = command(["ctest", "--test-dir", build, "--show-only=json-v1"], tree, args.test_timeout)
            if code == 0:
                present = {test["name"] for test in json.loads(listed)["tests"]}
                missing = set(tests) - present
                if missing:
                    code = -1
                    log += "\nMissing registered tests: " + ", ".join(sorted(missing))
        if code == 0:
            code, checked = command(test_command(build, tests), tree, args.test_timeout)
            log += checked
            if test_verdict(code, checked)[0] != "survived":
                code = -1
        (output / "baseline.log").write_text(log, encoding="utf-8")
        if code != 0:
            report(output, entries, rows, "baseline failed")
            raise RuntimeError(f"Unmodified baseline failed: {output / 'baseline.log'}")
        print(f"Unmodified baseline passed: {len(tests)} tests", flush=True)
        aborted = False
        for entry in valid:
            name, file = entry["id"], entry["file"]
            source, original = tree / file, originals[file]
            start = time.monotonic()
            row = {key: entry[key] for key in ("id", "domain", "file", "line", "tests")}
            try:
                old, new = patch_bytes(original, entry["old"], entry["new"])
                source.write_bytes(original.replace(old, new))
                code, log = command(build_command(build, entry["targets"], args.jobs), tree, args.build_timeout)
                if code != 0:
                    status = "build-timeout" if code is None else "build-error"
                    failed = []
                elif "ninja: no work to do." in log:
                    status, failed = "not-built", []
                else:
                    code, checked = command(test_command(build, entry["tests"]), tree, args.test_timeout)
                    log += "\n" + checked
                    status, failed = test_verdict(code, checked)
            finally:
                source.write_bytes(original)
            row.update(status=status, failed_tests=failed, seconds=round(time.monotonic() - start, 3))
            (output / (name + ".log")).write_text(log, encoding="utf-8")
            rows.append(row)
            report(output, entries, rows, "running")
            print(f"{name}: {status}" + (f" ({', '.join(failed)})" if failed else ""), flush=True)
            if status in ("build-timeout", "test-timeout"):
                aborted = True
                break
        if aborted:
            report(output, entries, rows, "aborted on timeout")
            raise RuntimeError(f"Mutation campaign timed out: {output / 'report.html'}")
        code, log = command(build_command(build, targets, args.jobs), tree, args.build_timeout)
        if code == 0:
            code, checked = command(test_command(build, tests), tree, args.test_timeout)
            log += checked
            if test_verdict(code, checked)[0] != "survived":
                code = -1
        (output / "restored.log").write_text(log, encoding="utf-8")
        if code != 0:
            report(output, entries, rows, "restored baseline failed")
            raise RuntimeError(f"Restored baseline failed: {output / 'restored.log'}")
    report(output, entries, rows, "complete")
    if len(rows) != len(entries) or any(row["status"] not in ("killed", "skipped-platform") for row in rows):
        raise RuntimeError(f"Mutation survivors or invalid mutations: {output / 'report.html'}")
