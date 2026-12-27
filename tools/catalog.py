#!/usr/bin/env python3
"""Group the Ghidra export by RTTI owner and build a local, searchable source tree."""

import argparse
from collections import Counter, defaultdict
import json
from pathlib import Path
import re
import shutil

from delphi import KNOWN, addr, ident, tsv, save_json
from layouts import export_layouts

LANDMARKS = {
    "0084f3d8": "Delphi application startup",
    "008385f8": "Main form creation",
    "00675614": "Menu panel click handler",
    "0082f7d0": "Read options",
    "006793a8": "Initialize Direct3D",
    "006e2c98": "Construct the program manager",
    "006e7a54": "Initialize the simulation",
    "006f6544": "Render a frame",
    "007860b0": "Read the global map file",
    "007922a0": "Read a map tile",
    "007f283c": "Calculate world tile width",
    "007f26a0": "Convert grid row to latitude",
    "007a795c": "Read terrain samples",
    "007a7d38": "Calculate terrain vertex coordinates",
    "007aacb4": "Generate terrain geometry",
    "007ab6ac": "Measure height above terrain",
    "0064307c": "Read a saved situation",
    "006427b8": "Write a saved situation",
    "00729154": "Load a timetable trip",
    "00734374": "Calculate scheduled stop times",
    "0072d434": "Load the timetable",
    "007d5374": "Calculate a vehicle update",
    "007d2aec": "Handle vehicle script callbacks",
    "007e9700": "Load a depot file",
    "005d1e68": "Parse vehicle scripts",
    "005d4b00": "Execute a script operation",
    "005d49c4": "Read or update script registers",
    "005d5e1c": "Choose the next script branch",
    "007f0908": "Evaluate a piecewise curve",
    "008022c0": "Write the application log",
}


def read_table(path):
    lines = path.read_text(encoding="utf8").split("\n")
    return [line.split("\t") for line in lines[1:] if line]


def category(a, f, owner, reason):
    if reason == "exception_fragment":
        return "handlers", a[:4]
    if owner:
        return ident(owner["unit"]), ident(owner["owner"])
    if reason == "unit_table":
        return "startup", "units"
    if reason == "forms_startup":
        return "startup", "Omsi"
    if reason == "inferred":
        for unit in ("mc_exprcalc", "mc_roadvehicle", "mc_hilfsfunktionen", "mc_logging", "mc_situation",
                     "mc_tutorialInterface", "mc_mapclass", "mc_criticalsection", "mc_language", "Vcl", "Direct3D9"):
            if f["name"].startswith(unit+"_"):
                return unit, "helpers"
        if f["name"].startswith("Delphi_"):
            return "runtime", "helpers"
        return "startup", "helpers"
    if "thunk" in f and "::" in f["thunk"]:
        return "imports", ident(f["thunk"].split("::")[0])
    return "by_address", a[:4]


def make_script(path, target, value):
    payload = json.dumps(value, separators=(",", ":"), ensure_ascii=True)
    path.write_text(target + "(" + payload + ");\n", encoding="utf8")


def script_ops(meta, assembly, strings):
    """Join parser string comparisons, opcode writes and switch destinations."""
    enums = {int(i): name for _, kind, i, name in read_table(meta / "enums.tsv") if kind == "TXPC_func"}
    targets = {int(i): (p, target) for i, p, target in read_table(meta / "op-targets.tsv")}
    lines = (assembly / "005d/005d1e68.asm").read_text().splitlines()
    locations = {line[:8]: i for i, line in enumerate(lines)}
    operations = {}
    for function, site, literal, token in strings:
        if function != "005d1e68" or not ("005d4108" <= literal <= "005d45b8"):
            continue
        if literal < "005d4284":
            token = "$" + token
        elif literal < "005d4384":
            continue
        start = locations[site]
        for instruction in lines[start+1:start+22]:
            store = re.search(r"MOV byte ptr \[EAX \+ 0xc\],(0x[\da-f]+)", instruction)
            if store:
                opcode = int(store[1], 16)
                if opcode in operations:
                    raise ValueError(f"Duplicate opcode at {site}")
                operations[opcode] = (opcode, token, enums[opcode], site, instruction[:8], *targets[opcode])
                break
    if set(operations) != set(range(48)):
        raise ValueError("Incomplete script opcode table")
    tsv(meta / "script-ops.tsv", "opcode token enum comparison store slot handler",
        (operations[i] for i in sorted(operations)))


def build(out):
    meta = out / "metadata"
    export = out / ".work/functions"
    info = json.loads((meta / "summary.json").read_text(encoding="utf8"))
    rtti = json.loads((meta / "rtti.json").read_text(encoding="utf8"))
    methods = {addr(m["va"]): m for m in reversed(rtti["methods"])}
    classes = {addr(int(a)): c["unit"]+"."+c["name"] for a, c in rtti["classes"].items()}
    layout = {addr(int(a)): dict(name=classes[addr(int(a))], size=c["size"], parent=addr(c["parent"]),
                                fields=[[f["offset"], f["name"], f["typename"]] for f in c["fields"]],
                                members=[]) for a, c in rtti["classes"].items()}
    dispatch = {}
    if (meta / "dispatch.tsv").is_file():
        for _, header, unit, cls, table, _, slot, target, label in read_table(meta / "dispatch.tsv"):
            dispatch.setdefault(target, dict(unit=unit, owner=cls, owner_addr=int(header, 16), table=table,
                                             slot=slot, name=label))
    paths, parents, exits = defaultdict(list), defaultdict(list), defaultdict(list)
    if (meta / "handlers.tsv").is_file():
        for parent, site, stub, _, kind, _, cls, _, entry, owner in read_table(meta / "handlers.tsv"):
            label = kind + (" " + cls if cls else "")
            paths[parent].append([label, site, entry])
            if parent != owner:
                parents[owner].append([label, site, parent])
        for fragment, site, dest, kind, owner in read_table(meta / "handler-edges.tsv"):
            if kind != "call":
                exits[fragment].append([kind, site, dest])
    helpers = {}
    if (meta / "helpers.tsv").is_file():
        for a, _, result, _, args in read_table(meta / "helpers.tsv"):
            helpers[a] = "Inferred helper (" + args + ") -> " + result
    events = defaultdict(list)
    if (meta / "events.tsv").is_file():
        for site, _, _, path, event, _, target in read_table(meta / "events.tsv"):
            if target:
                events[target].append(f"{path}.{event} @ {site}")
    imports = {iat: (dll, name) for iat, dll, name, _ in read_table(meta / "imports.tsv")}
    api_sites, thunk_imports = [], {}
    com_sites = []
    api_signatures = {}
    com_names = set()
    if (meta / "win32-abi.tsv").is_file():
        for owner, offset, symbol, convention, result, parameters in read_table(meta / "win32-abi.tsv"):
            if offset == "-":
                api_signatures[owner+"!"+symbol] = f"{convention} ({parameters.replace(',', ', ')}) → {result}"
            else:
                com_names.add(symbol)
    literals = {a: s for a, _, s in read_table(meta / "strings.tsv")}
    seeds = {a: reason for a, _, reason in read_table(meta / "seeds.tsv")}
    entries = (export / "exported.txt").read_text().splitlines()
    if not entries or len(entries) != len(set(entries)):
        raise ValueError("Empty or invalid export inventory")
    files, buckets = defaultdict(list), defaultdict(dict)
    listings = defaultdict(dict)
    ranges = []
    assembly = out / ".work/asm"
    counts = Counter()
    strings, calls, summary = [], [], Counter()
    index, referenced = {}, set()
    for a in entries:
        if not re.fullmatch("[0-9a-f]{8}", a):
            raise ValueError(f"Invalid address {a!r}")
        f = json.loads((export / a[:4] / (a+".json")).read_text(encoding="utf8"))
        if f["address"] != a:
            raise ValueError(f"Address mismatch at {a}")
        reason = "exception_fragment" if a in parents else seeds.get(a, "analysis")
        if reason == "exception_fragment":
            summary["fragment_bytes"] += f["size"]
            summary["exception_fragments"] += 1
        owner = methods.get(a) or (dispatch.get(a) if reason in {"vmt", "dynamic", "interface"} else None)
        unit, name = category(a, f, owner, reason)
        src = f"src/{unit}/{name}.c"
        code = f.get("code", "").strip()
        if code:
            if not code.endswith("}"):
                raise ValueError(f"Truncated C pseudocode at {a}")
            summary["pseudocode"] += 1
        else:
            code = "// Disassembly fallback\n" + f["assembly"].strip()
            summary["fallbacks"] += 1
        summary["functions"] += 1
        summary["body_bytes"] += f["size"]
        summary["thunks"] += "thunk" in f
        summary["rtti_addresses"] += a in methods
        summary["dispatch_only"] += bool(owner and a not in methods)
        summary["named"] += not f["name"].startswith(("FUN_", "thunk_FUN_"))
        warnings = re.findall(r"/\* WARNING: ([^\n*]+)", code)
        summary["warnings"] += len(warnings)
        if "thunk" in f and "::" in f["thunk"]:
            summary["external_thunk_warnings"] += len(warnings)
            summary["external_thunks"] += 1
        summary["functions_with_warnings"] += bool(warnings)
        for warning in warnings:
            counts[re.sub(r"\b(?:0x)?[0-9a-f]{6,}\b", "address", warning).strip()] += 1
        summary["lines"] += len(code.splitlines())
        notes = [f"{a} | {f['name']} | {f['size']} bytes | {reason}"]
        if a in methods:
            args = [("result_out" if arg["flags"] & 64 else arg["name"]) + ": " + arg["typename"]
                    for arg in owner.get("args", [])]
            notes.append(f"RTTI {owner['unit']}.{owner['owner']}.{owner['name']}(" +
                         ", ".join(args) + ") -> " + owner.get("returns", "?"))
        elif owner:
            notes.append(f"Inferred from {owner['unit']}.{owner['owner']} {reason} slot {owner['slot']}")
        elif a in helpers:
            notes.append(helpers[a])
        if a in parents:
            for label, site, parent in parents[a]:
                notes.append(f"{label} registered by {parent} at {site}. Locals belong to the interrupted frame.")
            for kind, site, dest in exits.get(a, ()):
                notes.append(f"{kind} at {site} to {dest} ends this view. See the original x86.")
        notes.extend("Form event " + binding for binding in events.get(a, ()))
        if "thunk" in f:
            notes.append("Thunk target " + f["thunk"])
        callees, refs, class_refs = set(), set(), []
        for site, to, kind in f["references"]:
            if to in imports:
                if "thunk" in f:
                    thunk_imports[a] = to
                else:
                    api_sites.append((a, site, to, *imports[to], kind))
            if "CALL" in kind or "JUMP" in kind:
                calls.append((a, site, to, kind))
                callees.add(to)
            if to in literals:
                strings.append((a, site, to, literals[to]))
                refs.add(to)
                referenced.add(to)
            if to in classes and to not in class_refs:
                class_refs.append(to)
        if class_refs:
            notes.append("Class references " + ", ".join(classes[t] for t in class_refs))
        header = "".join("// " + line.replace("\n"," ").replace("\r"," ") + "\n" for line in notes)
        files[src].append((a, header + code + "\n\n"))
        index[a] = dict(name=f["name"], file=src, bytes=f["size"], origin=reason,
                        warnings=len(warnings), calls=sorted(callees), refs=sorted(refs))
        if owner:
            obj = addr(owner["owner_addr"])
            layout[obj]["members"].append(a)
            index[a].update(owner=obj, description=notes[1])
        elif a in helpers:
            index[a]["description"] = helpers[a]
        for label, group in (("paths",paths), ("parents",parents), ("exits",exits)):
            if a in group:
                index[a][label] = group[a]
        if a in events:
            index[a]["events"] = events[a]
        if "thunk" in f:
            index[a]["thunk"] = f["thunk"]
        if "lpVtbl" in code:
            names = set()
            for number, line in enumerate(code.splitlines(), 1):
                for symbol in re.findall(r"lpVtbl\s*->\s*(\w+)", line):
                    if symbol in com_names:
                        com_sites.append((a, number, symbol))
                        names.add(symbol)
            if names:
                index[a]["com"] = sorted(names)
        buckets[a[:4]][a] = code
        if assembly.is_dir():
            listing = (assembly / a[:4] / (a + ".asm")).read_text(encoding="utf8").rstrip()
            if not listing:
                raise ValueError(f"Empty instruction listing at {a}")
            listings[a[:4]][a] = listing
            summary["assembly_listings"] += 1
            summary["instructions"] += listing.count("\n") + 1
            for instruction in listing.splitlines():
                pos, data, _ = instruction.split("  ", 2)
                start = int(pos,16)
                stop = start + (len(data)+1)//3
                if not ranges or ranges[-1][2] != a or start != ranges[-1][1]:
                    ranges.append([start,stop,a])
                else:
                    ranges[-1][1] = stop
    if info["sha256"] == KNOWN:
        missing = (set(methods) | set(LANDMARKS) | set(helpers) | set(events) | set(parents) | set(paths)).difference(index)
        if missing:
            raise ValueError(f"Missing validated functions: {sorted(missing)[:10]}")
        if buckets["005d"]["005d4b00"].count("case ") != 48:
            raise ValueError("The expression dispatcher lost cases")
        if (meta / "op-targets.tsv").is_file():
            script_ops(meta, assembly, strings)
    ranges.sort()
    if any(x[1] > y[0] for x,y in zip(ranges,ranges[1:])):
        raise ValueError("Overlapping instruction ranges")
    tsv(meta / "ranges.tsv", "first exclusive_end function", ((addr(x), addr(y), a) for x,y,a in ranges))
    for rel, bodies in sorted(files.items()):
        dest = out / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        with dest.open("w", encoding="utf8") as fd:
            fd.write("// Ghidra C pseudocode for review. See the metadata and project for types.\n\n")
            line = 3
            for a, text in bodies:
                index[a]["line"] = line
                fd.write(text)
                line += text.count("\n")
    tsv(meta / "functions.tsv", "address symbol path line bytes origin warnings",
        ((a, f["name"], f["file"], f["line"], f["bytes"], f["origin"], f["warnings"])
         for a, f in index.items()))
    tsv(meta / "calls.tsv", "caller instruction target type", calls)
    for caller, site, to, kind in calls:
        if to in thunk_imports:
            iat = thunk_imports[to]
            api_sites.append((caller, site, iat, *imports[iat], kind))
    api_sites = sorted(set(api_sites))
    tsv(meta / "api-refs.tsv", "caller instruction iat dll api kind", api_sites)
    for a, _, _, dll, name, _ in api_sites:
        used = index[a].setdefault("imports", [])
        if dll+"!"+name not in used:
            used.append(dll+"!"+name)
    tsv(meta / "com-refs.tsv", "function pseudocode_line member", com_sites)
    summary["com_references"] = len(com_sites)
    summary["com_functions"] = len({s[0] for s in com_sites})
    tsv(meta / "string_refs.tsv", "function instruction target text", strings)
    tsv(meta / "warnings.tsv", "description count", counts.most_common())
    summary.update(dict(source_files=len(files), strings_referenced=len(referenced),
                        direct_calls=sum("CALL" in k for *_, k in calls),
                        addresses_from_seeds=len(set(seeds) & set(index))))
    summary.update(export_layouts(meta, rtti))
    summary["event_handlers"] = len(events)
    summary["event_bindings"] = sum(map(len, events.values()))
    summary["noreturn_notes"] = counts["Subroutine does not return"]
    summary["switch_notes"] = (counts["Switch is manually overridden"] +
                               counts["Switch with 1 destination removed at address"])
    summary["ordinary_functions"] = summary["functions"]-summary["exception_fragments"]
    stats = dict(summary)
    stats["fallbacks"] = summary["fallbacks"]
    save_json(meta / "coverage.json", stats)
    web = out / "browser"
    web.mkdir(exist_ok=True)
    for group, data in buckets.items():
        make_script(web / (group+".js"), "loadSource", data)
    for group, data in listings.items():
        make_script(web / (group+".asm.js"), "loadAssembly", data)
    make_script(web / "catalog.js", "loadCatalog", dict(index=index, classes=layout, abi=api_signatures, ranges=ranges,
                strings={k:literals[k] for k in sorted(referenced)},
                landmarks=LANDMARKS if info["sha256"] == KNOWN else {}, coverage=stats))
    shutil.copyfile(Path(__file__).with_name("browser.html"), out / "index.html")
    notes = [
        "# OMSI 2 local decompilation", "",
        "[Open the offline source browser](index.html) or open the "
        "[Ghidra project](ghidra/OMSI-Linux.gpr) with its adjacent .rep folder in place.", "",
        f"This export contains **{summary['pseudocode']:,} C-like bodies** and "
        f"{summary['fallbacks']} disassembly fallbacks from the .text and .itext sections. "
        f"Of these, {summary['thunks']:,} are thunks. "
        "Treat the generated files as pseudocode. Ghidra infers types, control flow and "
        "intermediate expressions. Unknown functions are grouped by address.", "",
        f"Ghidra reported {summary['warnings']:,} warnings in {summary['functions_with_warnings']:,} "
        "functions. See [warning counts](metadata/warnings.tsv) for the breakdown. "
        f"This includes {summary['noreturn_notes']:,} notices for non-returning calls and "
        f"{summary['switch_notes']:,} switch notices. The latter include the restored paths "
        "out of Delphi finally blocks. "
        f"{summary['external_thunk_warnings']:,} warnings occur in DLL forwarding thunks.", "",
        "[Packed C++ reference layouts](metadata/layouts.hpp) contain "
        f"{summary['layouts']:,} object sizes and {summary['layout_fields']:,} checked member offsets "
        "including inherited members. [Exclusions](metadata/layout-exclusions.tsv) list overlapping "
        "or uncertain fields. All addresses here refer to the 32-bit program.", "",
        "## Starting points", "", "| Area | Address | File and line |",
        "| --- | --- | --- |",
    ]
    if info["sha256"] == KNOWN:
        for a, title in LANDMARKS.items():
            f = index[a]
            notes.append(f"| {title} | [{a}](index.html#{a}) | [{f['name']}, line {f['line']}]({f['file']}) |")
    notes += ["", "## Indexes", "",
              "- [Functions](metadata/functions.tsv), [calls](metadata/calls.tsv) and [strings by reference](metadata/string_refs.tsv)",
              "- [Classes](metadata/classes.tsv), [members](metadata/fields.tsv), [methods](metadata/methods.tsv), "
              "[records](metadata/records.tsv) and [enumerations](metadata/enums.tsv)",
              "- [PE imports](metadata/imports.tsv), [Windows API references](metadata/api-refs.tsv), "
              "[signature exclusions](metadata/untyped.tsv), "
              "[seeds](metadata/seeds.tsv) and [export counts](metadata/coverage.json)", "",
              "The project uses preferred-image virtual addresses for the binary with SHA-256 "
              + info["sha256"] + ". The Steam startup wrapper and external DLL implementations "
              "are outside this export.", ""]
    if summary["exception_fragments"]:
        notes.extend([f"The index includes {summary['ordinary_functions']:,} functions and "
                      f"{summary['exception_fragments']:,} separate [exception fragments](metadata/handlers.tsv) "
                      f"covering {summary['fragment_bytes']:,} additional bytes. Fragments run in the interrupted "
                      "frame. The C view ends at a [handler exit](metadata/handler-edges.tsv). See "
                      "[address ranges](metadata/ranges.tsv) for interior instruction ownership.", ""])
    if info.get("platform_imports"):
        notes.extend([f"[Supplemental signatures](metadata/win32-abi.tsv) cover {info['platform_imports']} DLL imports "
                      f"and {info['directx_slots']} slots in {info['directx_interfaces']} "
                      "[DirectX interfaces](metadata/interfaces.tsv). "
                      f"[COM references](metadata/com-refs.tsv) list {len(com_sites):,} occurrences of "
                      "recognized interface member names in the pseudocode. Line numbers begin at the "
                      "first line of each function, including hidden notes. Verify indirect calls in x86.", ""])
    if (meta / "helpers.tsv").is_file():
        notes.extend(["[Runtime helpers](metadata/helpers.tsv) have inferred Delphi signatures. "
                      "Stack locations are relative to ESP on function entry.", ""])
    if (meta / "events.tsv").is_file():
        notes.extend([f"The {info['forms']:,} [Delphi forms](metadata/forms.tsv) contain "
                      f"{info['components']-info['forms']:,} [child components](metadata/controls.tsv). "
                      f"Search the browser by control name or inspect the {summary['event_bindings']:,} "
                      f"[event bindings](metadata/events.tsv) to {len(events):,} functions.", ""])
    if (meta / "dispatch.tsv").is_file():
        notes.extend(["[Dispatch tables](metadata/dispatch.tsv) include inherited slots. "
                      "Class and slot labels for entries without method RTTI are inferred.", ""])
    if (meta / "script-ops.tsv").is_file():
        notes.extend(["[Script opcode map](metadata/script-ops.tsv) links parser instructions to dispatcher targets.", ""])
    (out / "README.md").write_text("\n".join(notes), encoding="utf8")
    print(json.dumps(stats, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    build(parser.parse_args().out)
