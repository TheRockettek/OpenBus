#!/usr/bin/env python3
"""Verify the per-form migration notes and build a private, offline event explorer."""

import argparse
from collections import Counter
import csv
import json
from pathlib import Path
import re
import tempfile

from delphi import PE
from forms import FormReader, resources
from verify_recovery import verify_forms

ROOT = Path(__file__).resolve().parents[1]
TEMPLATE = ROOT / "tools/form_view.html"
GUIDE = ROOT / "docs/forms.md"


def rows(path):
    with path.open(encoding="utf-8", newline="") as handle:
        yield from csv.DictReader(handle, delimiter="\t")


class LabelReader(FormReader):
    """Keep only display labels and layout metadata in this second pass."""

    def properties(self, depth):
        props = {}
        while self.peek():
            key = self.short()
            value = self.value(depth+1)
            if key in {"Caption", "Hint", "Visible", "Enabled", "TabVisible", "ActivePage", "PageIndex"}:
                if isinstance(value, (str, bool, int)):
                    props[key] = value
        self.take(1)
        return props, []


def read_labels(pe):
    labels = {}
    for _, _, start, size in resources(pe, 10):
        if size < 4 or pe.bytes(start, 4) != b"TPF0":
            continue
        reader = LabelReader(pe.bytes(start, size), start)
        for address, kind, _, path, _, props, _ in reader.read():
            if address in labels:
                raise ValueError(f"Repeated component at {address:08x}")
            labels[f"{address:08x}"] = (path, kind, props)
    return labels


def read_review():
    def link(cell):
        match = re.fullmatch(r"\[([^\]]+)\]\(([^)]+)\)", cell)
        if not match:
            raise ValueError(f"Expected a link, got {cell!r}")
        return match.groups()

    review = {}
    section = None
    for line in GUIDE.read_text(encoding="utf-8").splitlines():
        if line.startswith("## "):
            section = line[3:]
        if not line.startswith("| [T"):
            continue
        name, counts, task, status, code, scope = [s.strip() for s in line.strip("|").split("|")]
        cls, page = link(name)
        if cls in review or page != "../recovered/forms.html#"+cls or not section:
            raise ValueError(f"Bad or duplicate class link for {cls}")
        if status not in {"Direct", "Partial", "Reference"} or not scope:
            raise ValueError(f"Check status and scope for {cls}")
        action, chapter = link(task)
        source, address = link(code)
        if not re.fullmatch(r"[a-z0-9-]+\.md(#[a-z0-9_-]+)?", chapter):
            raise ValueError(f"Unexpected chapter path {chapter}")
        if not (ROOT/"docs"/chapter.split("#")[0]).is_file():
            raise ValueError(f"Chapter is missing for {cls}")
        if not re.fullmatch(r"\.\./(?:native|tests)/[\w./-]+", address):
            raise ValueError(f"Unexpected native source path {address}")
        path = (ROOT/"docs"/address).resolve()
        if not path.is_relative_to(ROOT) or path.name != source or not path.is_file():
            raise ValueError(f"Source is missing for {cls}")
        count, n = map(int, counts.split(" / "))
        if count < 0 or n < 0:
            raise ValueError(f"Invalid component count for {cls}")
        review[cls] = dict(count=count, n=n, task=action, status=status, source=path.relative_to(ROOT).as_posix(),
                           chapter=chapter.replace(".md", "").replace("#", "--"), scope=scope, section=section)
    return review


def catalog(pe, out):
    meta = out/"metadata"
    info = json.loads((meta/"summary.json").read_text(encoding="utf-8"))
    if pe.digest != info["sha256"]:
        raise ValueError("The input differs from the executable used for recovery")
    functions = {r["address"]: r for r in rows(meta/"functions.tsv")}
    report = {}
    verify_forms(pe, meta, info, functions, report)
    labels = read_labels(pe)
    review = read_review()
    forms, controls = {}, {}
    for f in rows(meta/"forms.tsv"):
        cls = f["class"]
        if cls in forms or cls not in review:
            raise ValueError(f"Missing or duplicate review for {cls}")
        expected = (review[cls]["count"], review[cls]["n"])
        if expected != (int(f["controls"]), int(f["events"])):
            raise ValueError(f"Update counts for {cls}, resources have {f['controls']} / {f['events']}")
        forms[cls] = {**f, **review[cls], "nodes": []}
    if set(forms) != set(review):
        raise ValueError(f"Review has unknown classes {sorted(set(review) - set(forms))}")
    sites = set()
    for c in rows(meta/"controls.tsv"):
        path, kind, props = labels.pop(c["address"])
        cls = c.pop("form")
        if path != c["path"] or kind != c["class"] or (cls, path) in controls:
            raise ValueError(f"Cannot match {cls}.{path} at {c['address']}")
        if c["parent"] and (cls, c["parent"]) not in controls:
            raise ValueError(f"Missing parent of {path}")
        control = {**c, "props": props, "bindings": []}
        forms[cls]["nodes"].append(control)
        controls[cls, path] = control
    if labels:
        raise ValueError("Some components are missing from the export")
    for e in rows(meta/"events.tsv"):
        control = controls[e.pop("form"), e.pop("path")]
        if e["site"] in sites:
            raise ValueError(f"Duplicate event at {e['site']}")
        sites.add(e["site"])
        target = functions[e["target"]]
        e.pop("unit")
        control["bindings"].append({**e, "symbol": target["symbol"], "warnings": int(target["warnings"])})
    report["review"] = dict(Counter(f["status"] for f in forms.values()))
    report["bound_components"] = sum(bool(c["bindings"]) for c in controls.values())
    report["labelled_components"] = sum(bool(c["props"].get("Caption") or c["props"].get("Hint"))
                                        for c in controls.values())
    return dict(sha256=pe.digest, summary=report, forms=list(forms.values()))


def page(data):
    text = TEMPLATE.read_text(encoding="utf-8")
    if text.count("{{DATA}}") != 1:
        raise ValueError("Expected a single catalog placeholder")
    payload = json.dumps(data, separators=(",", ":"), ensure_ascii=True)
    # Even a caption containing </script> must remain text.
    payload = payload.replace("<", "\\u003c").replace(">", "\\u003e").replace("&", "\\u0026")
    return text.replace("{{DATA}}", payload).encode()


def write(file, body):
    if file.is_symlink() or (file.exists() and (not file.is_file() or
            b"<!-- Generated by tools/form_audit.py -->" not in file.read_bytes()[:128])):
        raise ValueError(f"Refusing to replace unrelated output {file}")
    with tempfile.NamedTemporaryFile(dir=file.parent, prefix=".forms-", delete=False) as handle:
        temp = Path(handle.name)
        handle.write(body)
    temp.replace(file)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("out", type=Path, nargs="?", default=ROOT/"recovered")
    parser.add_argument("--check", action="store_true", help="verify the report without writing it")
    args = parser.parse_args()
    output = args.out.resolve()
    if output.is_relative_to(args.executable.resolve().parent):
        raise SystemExit("Keep recovery output outside the installation")
    data = catalog(PE(args.executable), output)
    print(json.dumps(data["summary"], sort_keys=True))
    file = output/"forms.html"
    body = page(data)
    if args.check:
        if file.is_symlink() or not file.is_file() or file.read_bytes() != body:
            raise SystemExit(f"Stale or absent {file}. Run tools/form_audit.py without --check.")
    else:
        write(file, body)
    print(f"{len(body):,} bytes  {file}")
