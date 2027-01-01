#!/usr/bin/env python3
"""Combine the native guides and rebuildable sources into one searchable local file."""
import argparse
from collections import Counter
import html
import json
import posixpath
from pathlib import Path
import re
from urllib.parse import unquote, urlsplit

from bs4 import BeautifulSoup
import markdown

from project_files import ROOT, source_texts


GROUPS = [
    ("Getting started", [
        ("overview", "Overview"), ("visual-parity", "Visual parity plan"), ("build", "Build and install"),
        ("native", "Driving and controls"), ("actions", "Action menu and mouse"), ("preferences", "Preferences and presets"),
        ("controls", "Wheels and keyboards"),
        ("saves", "Save browser"), ("drivers", "Drivers and logbooks"), ("duties", "Find a bus"), ("situation", "Situations and weather"),
        ("tutorials", "Driving lessons"), ("conditions", "Time and weather"),
        ("coverage", "Coverage and limitations"),
    ]),
    ("Runtime", [
        ("architecture", "Architecture and saves"), ("inspector", "Scene inspector"), ("runtime", "VM and data readers"),
        ("rendering", "Graphics and Diligent"), ("profiling", "Frame timings"),
        ("performance-investigations", "Performance investigations"), ("assets", "Models and textures"),
        ("sky", "Sky and lighting"), ("lighting", "Lighting comparisons"), ("audio", "Audio and announcements"),
    ]),
    ("The bus", [
        ("vehicle", "Controls and physics"), ("articulation", "Articulated joints"), ("workshop", "Service and repairs"), ("cab", "Cab and climate"), ("terminal", "Console and printer"),
        ("compatibility", "Vehicle compatibility"),
        ("passengers", "Cabin and passengers"), ("waiting", "Waiting at bus stops"), ("actors", "Human pose inspector"), ("ticketing", "Fares and ticket sales"),
        ("collision", "Collisions"),
    ]),
    ("World and services", [
        ("world", "Maps, roads and traffic"), ("roads", "Road edge checks"), ("editor", "Map editor"), ("chrono", "Date layers"),
        ("navigation", "Routes and driving"), ("timetable", "Timetable workbench"), ("scheduled-traffic", "Scheduled buses"),
        ("rail", "Rail and crossings"),
    ]),
    ("Reference", [
        ("validation", "Validation"), ("project-review", "Project review"), ("forms", "Windows forms and Linux features"), ("recovery", "Ghidra and provenance"),
        ("linux", "Windows comparison"),
    ]),
]
PAGES = {("README.md" if slug == "overview" else f"docs/{slug}.md"): (slug, label, group)
         for group, titles in GROUPS for slug, label in titles}
OUTPUT = ROOT / "docs/index.html"
EXTERNAL = ("recovered/", "build/")


def link_to(path, href, sources):
    link = urlsplit(href)
    if link.scheme == "https":
        return href
    if link.scheme or link.netloc or link.path.startswith("/"):
        raise ValueError(f"{path}: invalid link {href}")
    target = posixpath.normpath(posixpath.join(posixpath.dirname(path), unquote(link.path))) if link.path else path
    if target == "docs/index.html":
        return "#overview"
    if target == "wiki/index.html":
        return "../wiki/index.html"
    frag = unquote(link.fragment)
    if target in PAGES:
        return "#" + PAGES[target][0] + ("--" + frag if frag else "")
    if target.startswith(EXTERNAL):
        return "../" + target + ("/" if link.path.endswith("/") else "") + ("#" + frag if frag else "")
    if target in sources:
        if frag:
            if not re.fullmatch(r"L[1-9]\d*", frag) or int(frag[1:]) > len(sources[target].splitlines()):
                raise ValueError(f"{path}: missing source line {href}")
        return "#src/" + target + (":" + frag if frag else "")
    if any(name.startswith(target + "/") for name in sources):
        return "#src/" + target + "/"
    raise ValueError(f"{path}: file is missing or outside the project inventory: {href}")


def validate_tables(path, raw):
    # Python-Markdown can discard cells beyond the header width or insert
    # empty cells. Catch accidental row joins before converting to HTML.
    active = False
    columns = None
    for n, line in enumerate(raw.splitlines(), 1):
        if line.startswith(("```", "~~~")):
            active = not active
        if active or not line.startswith("|"):
            columns = None
            continue
        # Escaped dividers and pipes in code spans are cell content.
        clean = re.sub(r"(`+).*?\1", "", line.rstrip())
        count = len(re.findall(r"(?<!\\)\|", clean)) - 1
        if not clean.endswith("|") or count < 1:
            raise ValueError(f"{path}:{n}: incomplete table row")
        if columns is not None and count != columns:
            raise ValueError(f"{path}:{n}: {count} cells, expected {columns}")
        columns = count
    if active:
        raise ValueError(f"{path}: unclosed code block")


def render_chapter(path, slug, label, group, sources, targets, ids):
    raw = (ROOT / path).read_text(encoding="utf-8")
    validate_tables(path, raw)
    rendered = markdown.markdown(raw, extensions=["tables", "fenced_code", "sane_lists", "toc"])
    dom = BeautifulSoup(rendered, "html.parser")
    if len(dom.select("h1")) != 1:
        raise ValueError(f"{path}: expected a single top heading")
    for heading in dom.select("h1,h2,h3,h4,h5,h6"):
        heading["id"] = slug if heading.name == "h1" else slug + "--" + heading["id"]
        ids[heading["id"]] += 1
    for a in dom.select("a[href]"):
        if path == "README.md" and a["href"] == "docs/index.html":
            shortcut = a.find_parent("p")
            if shortcut:
                shortcut.clear()
                shortcut.append("Press / to search the chapters or source. Use the chapter list to find controls, service examples and the Diligent porting guide.")
                continue
        href = link_to(path, a["href"], sources)
        a["href"] = href
        if href == "../wiki/index.html":
            continue
        if href.startswith("../"):
            a["class"] = "private"
            a["title"] = "Separate local output in your workspace"
        elif href.startswith("https://"):
            a["rel"] = "noreferrer"
        elif not href.startswith("#src/"):
            targets.append((href[1:], path))
    # Make exact source file mentions work in the bundled manual as well.
    for code in dom.select("code"):
        if code.parent.name == "pre" or code.find_parent("a") is not None:
            continue
        match = re.fullmatch(r"(?:\./)?([^:\s]+)(?::(\d+))?", code.get_text())
        if not match or match[1] not in sources:
            continue
        href = "#src/" + match[1]
        if match[2] and 1 <= int(match[2]) <= len(sources[match[1]].splitlines()):
            href += ":L" + match[2]
        code.wrap(dom.new_tag("a", href=href))
    for table in dom.select("table"):
        table.wrap(dom.new_tag("div", attrs={"class": "scroll", "tabindex": "0"}))
    if dom.select("script,iframe,object,embed,style,img"):
        raise ValueError(f"{path}: unexpected external or active element")
    words = len(dom.get_text(" ", strip=True).split())
    return (f'<article data-page="{slug}" data-label="{html.escape(label)}" '
            f'data-group="{html.escape(group)}" data-path="{path}">{dom}</article>\n', words)


def make_manual():
    docs = {p.relative_to(ROOT).as_posix() for p in (ROOT / "docs").rglob("*.md") if p.name != "AGENTS.md"}
    if docs != set(PAGES) - {"README.md"}:
        raise ValueError(f"section list and docs differ: {docs.symmetric_difference(set(PAGES) - {'README.md'})}")
    sources = dict(source_texts())
    ids, links, articles, words = Counter(), [], [], 0
    for path, (slug, label, group) in PAGES.items():
        chapter, count = render_chapter(path, slug, label, group, sources, links, ids)
        words += count
        articles.append(chapter)
    for key, count in ids.items():
        if count != 1:
            raise ValueError(f"duplicate anchor {key}")
    broken = sorted({(path, target) for target, path in links if target not in ids})
    if broken:
        raise ValueError(f"broken section links {broken}")
    values = {
        "CHAPTERS": "".join(articles), "COUNT": str(len(PAGES)), "WORDS": f"{words:,}",
        "FILES": str(len(sources)), "HEADINGS": str(sum(ids.values())),
        "SOURCES": json.dumps(sources, ensure_ascii=True, separators=(",", ":")).replace("<", r"\u003c"),
    }
    template = (ROOT / "tools/manual.html").read_text(encoding="utf-8")
    page = re.sub(r"@@([A-Z]+)@@", lambda match: values[match[1]], template)
    print(f"{len(PAGES)} chapters, {words:,} words, {len(ids)} headings, {len(links)} chapter links, "
          f"{len(sources)} source files")
    return page.encode("utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="validate the book without writing")
    args = parser.parse_args()
    data = make_manual()
    if OUTPUT.is_symlink():
        raise SystemExit("Refusing to use a symbolic link for the manual")
    if args.check:
        if not OUTPUT.is_file() or OUTPUT.read_bytes() != data:
            raise SystemExit("Stale offline manual. Run python3 tools/manual.py after source changes.")
    else:
        OUTPUT.write_bytes(data)
    print(f"{len(data):,} bytes  {OUTPUT}")


if __name__ == "__main__":
    main()
