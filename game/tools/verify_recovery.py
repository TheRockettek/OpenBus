#!/usr/bin/env python3
"""Audit the local Ghidra export against the installed PE and optional original MCP replies."""

import argparse
from bisect import bisect_right
from collections import Counter, defaultdict
import json
from pathlib import Path
import re
import struct
import uuid

from catalog import read_table
from delphi import KNOWN, PE, addr, save_json, tsv


def check(condition, message):
    if not condition:
        raise ValueError(message)


def verify_mcp(meta, folder, index, report):
    inventory = meta / "mcp-functions.json"
    if not inventory.exists():
        check(folder is None, "Missing MCP function inventory")
        return
    entries = json.loads(inventory.read_text())
    addresses = {item["address"] for item in entries}
    check(len(addresses) == len(entries), "Duplicate MCP function addresses")
    check(addresses <= index.keys(), "The export misses functions from Ghidra MCP")
    report["mcp_addresses"] = len(addresses)
    if folder is None:
        return
    replies = {}
    for batch in sorted(folder.glob("batch-*.json")):
        for a, row in json.loads(batch.read_text()).items():
            check(a == row["address"] == row["entry_point"] and a not in replies, f"Invalid MCP reply at {a}")
            replies[a] = row
    check(replies.keys() == addresses, "MCP reply addresses do not match inventory")
    rows = []
    for a, row in sorted(replies.items()):
        body = row.get("decompiled_code") or ""
        status = "unavailable" if not body else "truncated" if row.get("decompiled_code_note") else "provided"
        rows.append((a, row["name"], status, len(body), index[a][1]))
    tsv(meta / "mcp-audit.tsv", "address original_symbol status characters current_symbol", rows)
    report["mcp_replies"] = Counter(row[2] for row in rows)


def verify_script_ops(pe, meta, out):
    table = read_table(meta / "script-ops.tsv")
    sources = Path(__file__).resolve().parent.parent / "native"
    name_block = (sources / "program.cpp").read_text().split("std::array<View, 48> names{", 1)[1].split("};", 1)[0]
    tokens = re.findall(r'"([^"]*)"', name_block)
    check(len(tokens) == len(table) == 48, "Missing script operations")
    handlers = {line[:8] for line in (out / ".work/asm/005d/005d4b00.asm").read_text().splitlines()}
    for i, (opcode, token, _, compare, store, slot, handler) in enumerate(table):
        check(int(opcode) == i and tokens[i] == token, f"Token mismatch at opcode {i}")
        pos = int(compare, 16)
        check(pe.byte(pos) == 0xBA, f"Unexpected token load at {compare}")
        literal = pe.dword(pos + 1)
        expected = token[1:] if token.startswith("$") else token
        encoded = (expected + "\0").encode("cp1252" if token.startswith("$") else "utf-16le")
        check(pe.bytes(literal, len(encoded)) == encoded,
              f"Token literal differs at opcode {i}")
        check(pe.bytes(int(store, 16), 4) == bytes((0xc6, 0x40, 0x0c, i)), f"Opcode store differs at {store}")
        check(int(slot, 16) == 0x5D4C2F + 4 * i and addr(pe.dword(int(slot, 16))) == handler
              and handler in handlers, f"Handler differs at opcode {i}")
    machine = (sources / "machine.cpp").read_text()
    masks = struct.unpack("<QQ", pe.bytes(0x5D5C5C, 16))
    for mask, action in zip(masks, ["pop(stack)", "push(t)"]):
        check(f"0x{mask:x}ULL & bit) != 0) {action}" in machine, f"Numeric stack mask differs for {action}")


def verify_forms(pe, meta, identity, index, report):
    forms = read_table(meta / "forms.tsv")
    controls = read_table(meta / "controls.tsv")
    events = read_table(meta / "events.tsv")
    methods = {(a, unit.casefold(), cls.casefold(), method.casefold())
               for a, unit, cls, method, *_ in read_table(meta / "methods.tsv")}
    classes = {(a, unit.casefold(), cls.casefold()) for a, _, unit, cls, *_ in read_table(meta / "classes.tsv")}
    check(len(forms) == identity["forms"], "Form count differs")
    check(len(controls) == identity["components"], "Component count differs")
    check(len(events) == identity["event_bindings"], "Event count differs")
    check(len({row[0] for row in events}) == len(events), "Duplicate form event site")
    owners = {(cls, path) for _, cls, path, *_ in controls}
    children = Counter(row[1] for row in controls if row[3])
    bindings = Counter(row[2] for row in events)
    for va, _, _, unit, cls, name, header, _, _, count, n, _ in forms:
        check(pe.bytes(int(va, 16), 4) == b"TPF0", f"Bad form signature at {va}")
        check((header, unit.casefold(), cls.casefold()) in classes and (cls, name) in owners,
              f"Missing form class or component at {va}")
        check(children[cls] == int(count) and bindings[cls] == int(n), f"Form counts differ at {va}")
    for site, cls, path, parent, kind, *_ in controls:
        pos = int(site, 16)
        if pe.byte(pos) & 0xf0 == 0xf0:
            flags = pe.byte(pos)
            pos += 1
            if flags & 2:
                pos += 1 + {2: 1, 3: 2, 4: 4, 19: 8}[pe.byte(pos)]
        check(not parent or (cls, parent) in owners, f"Missing parent at {site}")
        check(pe.pascal(pos) == kind and pe.pascal(pos + 1 + pe.byte(pos)) == path.split(".")[-1],
              f"Control name or class differs at {site}")
    for site, unit, cls, path, event, handler, target in events:
        pos = int(site, 16)
        value = pos + pe.byte(pos) + 1
        check((cls, path) in owners and pe.pascal(pos) == event, f"Bad event at {site}")
        check(pe.byte(value) in (6, 7) and pe.pascal(value+1) == handler, f"Bad handler at {site}")
        check((target, unit.casefold(), cls.casefold(), handler.casefold()) in methods and target in index,
              f"Missing event method at {site}")
    report["forms"] = len(forms)
    report["child_controls"] = len(controls) - len(forms)
    report["form_event_bindings"] = len(events)
    report["form_handlers"] = len({row[-1] for row in events})
    check(report["form_handlers"] == identity["event_methods"], "Event handler count differs")


def verify_platform(pe, meta, identity, report, thunks, index):
    interfaces = {}
    totals = {}
    modeled = {}
    for address, unit, name, iid, parent, declared, total, count in read_table(meta / "interfaces.tsv"):
        pos = int(address, 16)
        header = pos + 6 + len(name.encode("cp1252"))
        check(pe.dword(pos) == pos+4 and pe.pascal(pos+5) == name, f"Bad interface at {address}")
        check(str(uuid.UUID(bytes_le=pe.bytes(header+5,16))) == iid and pe.pascal(header+21) == unit,
              f"Interface identity differs at {address}")
        check(pe.word(header+22+pe.byte(header+21)) == int(declared), f"Slot count differs at {address}")
        interfaces[pos] = (name, parent, pe.dword(header), int(declared))
        totals[pos] = int(total)
        if int(count):
            check(int(count) == int(total), f"Incomplete interface table {name}")
            modeled[name] = int(count)
    for pos, (name, parent, base, declared) in interfaces.items():
        check((not base and not parent) or (base in interfaces and interfaces[base][0] == parent),
              f"Parent differs for {name}")
        check(totals[pos] == declared + totals.get(base, 0), f"Total differs for {name}")
    offsets = Counter()
    imported = set()
    members = set()
    for owner, offset, name, convention, result, params in read_table(meta / "win32-abi.tsv"):
        if offset == "-":
            key = owner+"!"+name
            check(key in thunks, f"Missing external function {key}")
            for prototype in thunks[key]:
                check(not prototype.startswith("undefined ") and convention in prototype,
                      f"Missing ABI in {prototype}")
                check(prototype.count(",") == params.count(","), f"Argument count differs for {key}")
            imported.add(key)
        else:
            check(int(offset, 16) == offsets[owner]*4, f"Bad COM slot {owner} + {offset}")
            check(params.startswith("self:"+owner+"*"), f"Invalid COM receiver {owner}")
            offsets[owner] += 1
            members.add(name)
    check(dict(offsets) == modeled, "COM tables differ from interface slot counts")
    check(len(imported) == identity["platform_imports"] and len(offsets) == identity["directx_interfaces"]
          and sum(offsets.values()) == identity["directx_slots"], "Platform totals differ")
    refs = read_table(meta / "com-refs.tsv")
    for a, number, symbol in refs:
        check(a in index and int(number) > 0 and symbol in members, f"Unknown COM reference {symbol}")
    report["typed_imports"] = len(imported)
    report["com_tables"] = len(offsets)
    report["com_slots"] = sum(offsets.values())
    report["com_references"] = len(refs)


def verify_handlers(pe, meta, identity, index, report, ranges):
    table = [(int(a,16), int(b,16), f) for a,b,f in read_table(meta / "ranges.tsv")]
    check(table == sorted(ranges), "Browser address ranges differ from listings")
    starts = [x[0] for x in table]

    def locate(va):
        p = int(va,16)
        i = bisect_right(starts,p)-1
        check(i >= 0 and p < table[i][1], f"Unmapped code address {va}")
        return table[i][2]

    def jump(a):
        n = {0xeb: 1, 0xe9: 4}[pe.byte(a)]
        return addr(a+1+n+int.from_bytes(pe.bytes(a+1,n), "little", signed=True))

    classes = {a:n for a,_,_,n,*_ in read_table(meta / "classes.tsv")}
    records = read_table(meta / "registrations.tsv")
    handlers = read_table(meta / "handlers.tsv")
    check(records == [r[1:-1] for r in handlers], "Exception registration order differs")
    sites, entries, fragments = set(), Counter(), set()
    for parent, site, stub, dispatch, kind, header, cls, reference, entry, owner in handlers:
        check(locate(site) == parent and locate(entry) == owner, f"Bad handler owner {site}")
        a,b,r = (int(item,16) for item in (site,stub,reference))
        check(pe.byte(a)==0x68 and pe.dword(a+1)==b and jump(b)==dispatch, f"Handler stub at {stub}")
        if kind == "finally":
            check(r==b+5 and jump(r)==entry, f"Bad cleanup at {stub}")
        elif kind in ("on","else"):
            check(b+13 <= r < b+13+pe.dword(b+5)*8 and (r-b-13)%8 == 0, f"Invalid handler table at {stub}")
            check(addr(pe.dword(r-4))==header and addr(pe.dword(r))==entry, f"Bad exception record {reference}")
            check((kind=="else" and header=="00000000") or (cls and classes.get(header)==cls),
                  f"Bad exception class at {reference}")
        else:
            check(kind in ("except","runtime") and b+5==int(entry,16), f"Bad catch-all at {stub}")
        sites.add(site)
        entries[kind] += 1
        if owner != parent:
            check(owner == entry and index[owner][5] == "exception_fragment", f"Wrong fragment {entry}")
            fragments.add(owner)
    check(dict(entries)==identity["exception_entries"], "Exception totals differ")
    exits = Counter()
    for a, site, dest, kind, target in read_table(meta / "handler-edges.tsv"):
        check(a in fragments and locate(site) == a and locate(dest)==target, f"Bad handler transfer {site}")
        exits[kind] += 1
    report.update(ordinary_functions=len(index)-len(fragments), exception_fragments=len(fragments),
                  registrations=len(sites), exception_entries=entries, handler_edges=exits, code_ranges=len(table))


def verify(exe, out, folder):
    pe = PE(exe)
    meta = out / "metadata"
    raw = out / ".work/functions"
    identity = json.loads((meta / "summary.json").read_text())
    coverage = json.loads((meta / "coverage.json").read_text())
    check(identity["sha256"] == pe.digest, "Executable SHA-256 differs from analysis")
    entries = (raw / "exported.txt").read_text().splitlines()
    rows = read_table(meta / "functions.tsv")
    index = {row[0]: row for row in rows}
    check(len(index) == len(rows) == len(entries) == coverage["functions"] and set(index) == set(entries),
          "Address inventory mismatch")
    report = dict(sha256=pe.digest, functions=len(index))
    verify_mcp(meta, folder, index, report)

    thunks = defaultdict(set)
    sources = defaultdict(list)
    for row in rows:
        sources[row[2]].append(row)
    checked = Counter()
    ranges = []
    covered = bytearray(len(pe.raw))
    for filename, entries in sources.items():
        src = (out / filename).read_text(encoding="utf-8").split("\n")
        for a, name, _, line, size, reason, _ in entries:
            header = f"// {a} | {name} | {size} bytes | {reason}"
            check(src[int(line)-1] == header, f"Source index differs at {a}")
            f = json.loads((raw / a[:4] / (a + ".json")).read_text())
            if "::" in f.get("thunk", ""):
                dll, symbol = f["thunk"].split("::", 1)
                thunks[dll.lower()+"!"+symbol].add(f["signature"])
            body = f.get("code", "").strip()
            check(f["address"] == a and f["name"] == name and f["size"] == int(size), f"Bad export at {a}")
            if body:
                start = int(line)
                while src[start].startswith("// "):
                    start += 1
                check(src[start:start + body.count("\n") + 1] == body.split("\n"), f"Body changed at {a}")
                checked["pseudocode"] += 1
            total, entry_seen = 0, False
            listing = out / ".work/asm" / a[:4] / (a + ".asm")
            for instruction in listing.read_text().splitlines():
                pos, hexbytes, mnemonic = instruction.split("  ", 2)
                data = bytes.fromhex(hexbytes)
                va = int(pos, 16)
                if not ranges or ranges[-1][2] != a or ranges[-1][1] != va:
                    ranges.append((va,va+len(data),a))
                else:
                    ranges[-1] = (ranges[-1][0],va+len(data),a)
                check(1 <= len(data) <= 15 and mnemonic.strip() and pe.executable(va), f"Bad instruction at {pos}")
                off = pe.off(va, len(data))
                check(pe.raw[off:off + len(data)] == data, f"Instruction differs from PE at {pos}")
                check(not any(covered[off:off + len(data)]), f"Overlapping bodies at {pos}")
                covered[off:off + len(data)] = b"\1" * len(data)
                total += len(data)
                checked["instructions"] += 1
                entry_seen |= pos == a
            check(entry_seen and total == int(size), f"Body length differs at {a}: {total} vs {size}")
            checked["assembly_listings"] += 1
            checked["body_bytes"] += total
    check(all(coverage[k] == v for k, v in checked.items()), "Totals differ from source catalog")
    report.update(checked)
    report["source_files"] = len(sources)
    seeds = {a for a, _, _ in read_table(meta / "seeds.tsv")}
    methods = {row[0] for row in read_table(meta / "methods.tsv")}
    check(methods <= index.keys(), "Missing Delphi methods")
    report["rtti_addresses"] = len(methods)
    report["missing_seeds"] = sorted(seeds - index.keys())
    tables = Counter()
    for pointer, _, _, _, table, _, _, target, _ in read_table(meta / "dispatch.tsv"):
        check(addr(pe.dword(int(pointer, 16))) == target and target in index, f"Bad dispatch slot at {pointer}")
        tables[table] += 1
    check(tables == identity["dispatch_slots"], "Dispatch counts differ")
    report["dispatch_slots"] = tables
    helpers = {a for a, *_ in read_table(meta / "helpers.tsv")}
    check(helpers <= index.keys(), "Missing Delphi runtime helper")
    report["runtime_helpers"] = len(helpers)
    if identity.get("exception_entries"):
        verify_handlers(pe, meta, identity, index, report, ranges)
    if identity.get("platform_imports"):
        verify_platform(pe, meta, identity, report, thunks, index)
    if (meta / "forms.tsv").exists():
        verify_forms(pe, meta, identity, index, report)
    if pe.digest == KNOWN:
        check(not report["missing_seeds"], "The supplied executable has unresolved seeds")
        verify_script_ops(pe, meta, out)
        report["native_opcode_matches"] = 48
    save_json(meta / "verification.json", report)
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--mcp-dir", type=Path, help="folder with the original batch-*.json replies")
    args = parser.parse_args()
    folder = args.mcp_dir
    if not folder and (args.out / "metadata/mcp").is_dir():
        folder = args.out / "metadata/mcp"
    verify(args.exe, args.out, folder)
