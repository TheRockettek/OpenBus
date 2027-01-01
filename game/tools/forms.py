"""Decode the structural and event metadata of the local Delphi form resources.

Intentionally skip artwork and other binary payloads. Addresses in this module
are virtual addresses in the PE image, including the control and event sites.
"""

from collections import defaultdict
import re


def resources(pe, kind):
    """Read leaves of the PE resource tree for a single numeric resource type."""
    rva, length = pe.dirs[2]
    if not rva:
        return
    base = pe.base + rva

    def tree(offset, keys):
        if offset + 16 > length or len(keys) >= 3:
            raise ValueError("Invalid PE resource tree")
        pos = base + offset
        n = pe.word(pos + 12) + pe.word(pos + 14)
        if offset + 16 + n * 8 > length:
            raise ValueError("Truncated resource directory")
        for i in range(n):
            entry = pos + 16 + 8*i
            label, dest = pe.dword(entry), pe.dword(entry+4)
            if label & 0x80000000:
                name = base + (label & 0x7fffffff)
                label = pe.bytes(name+2, pe.word(name)*2).decode("utf-16le")
            if not keys and label != kind:
                continue
            if dest & 0x80000000:
                yield from tree(dest & 0x7fffffff, keys + [label])
            elif len(keys) == 2 and dest + 16 <= length:
                record = base + dest
                yield keys[1], label, pe.base + pe.dword(record), pe.dword(record+4)
            else:
                raise ValueError("Invalid resource leaf")
    yield from tree(0, [])


class FormReader:
    def __init__(self, data, va):
        self.data = data
        self.base = va
        self.cursor = 4
        self.nodes = []
        self.skipped = 0

    def fail(self, message):
        raise ValueError(f"Form resource at {self.base+self.cursor:08x}: {message}")

    def take(self, n):
        p = self.cursor
        if n < 0 or p + n > len(self.data):
            self.fail("unexpected end of stream")
        self.cursor += n
        return self.data[p:self.cursor]

    def uint(self, n):
        return int.from_bytes(self.take(n), "little")

    def peek(self):
        if self.cursor >= len(self.data):
            self.fail("missing terminator")
        return self.data[self.cursor]

    def short(self):
        return self.take(self.uint(1)).decode("cp1252", "replace")

    def value(self, depth):
        if depth > 80:
            self.fail("nested property limit exceeded")
        tag = self.uint(1)
        if tag in (0, 13):
            return None
        if tag == 1:  # TValueType.vaList
            while self.peek():
                self.value(depth + 1)
            self.take(1)
        elif tag in (2, 3, 4, 19):
            return int.from_bytes(self.take({2:1, 3:2, 4:4, 19:8}[tag]), "little", signed=True)
        elif tag in (5, 15, 16, 17, 21):
            self.take({5:10, 15:4, 16:8, 17:8, 21:8}[tag])
        elif tag in (6, 7):
            return self.short()
        elif tag in (8, 9):
            return tag == 9
        elif tag in (10, 12, 18, 20):
            size = self.uint(4) * (2 if tag == 18 else 1)
            self.take(size)
            if tag == 10:
                self.skipped += size
        elif tag == 11:  # set of identifiers
            while self.short():
                pass
        elif tag == 14:  # collection of property lists
            while self.peek():
                if self.peek() in (2, 3, 4):
                    self.value(depth + 1)
                if self.uint(1) != 1:
                    self.fail("expected collection item")
                self.properties(depth + 1)
            self.take(1)
        else:
            self.fail(f"unknown property type {tag}")
        return None

    def properties(self, depth):
        props, events = {}, []
        while self.peek():
            location = self.base + self.cursor
            name = self.short()
            value = self.value(depth + 1)
            if name in {"Left", "Top", "Width", "Height", "ClientWidth", "ClientHeight", "TabOrder", "Align"}:
                props[name] = value
            if isinstance(value, str) and re.search(r"(^|\.)On[A-Z]", name):
                events.append((location, name, value))
        self.take(1)
        return props, events

    def component(self, parent="", depth=0):
        if depth > 100:
            self.fail("nested component limit exceeded")
        location = self.base + self.cursor
        if self.peek() & 0xf0 == 0xf0:
            flags = self.uint(1)
            if flags & 2:
                self.value(depth)
        kind, name = self.short(), self.short()
        if not kind or not kind.isprintable():
            self.fail("invalid class name")
        path = parent + "." + name if parent else name
        props, events = self.properties(0)
        self.nodes.append((location, kind, name, path, parent, props, events))
        while self.peek():
            self.component(path, depth + 1)
        self.take(1)

    def read(self):
        self.component()
        if self.cursor != len(self.data):
            self.fail("trailing component data")
        return self.nodes


def tables(pe, classes, methods):
    """Match DFM names to the form class, its fields and the published methods."""
    forms, controls, events = [], [], []
    types = defaultdict(list)
    for h, c in classes.items():
        types[c["name"].casefold()].append(h)
    routines = defaultdict(set)
    for m in methods:
        routines[m["owner_addr"], m["name"].casefold()].add(m["va"])

    def address(a):
        return f"{a:08x}"

    for resource, language, start, size in resources(pe, 10):
        if size < 4 or pe.bytes(start, 4) != b"TPF0":
            continue
        reader = FormReader(pe.bytes(start, size), start)
        nodes = reader.read()
        _, form_class, form_name, _, _, dimensions, _ = nodes[0]
        candidates = types[form_class.casefold()]
        if len(candidates) != 1:
            raise ValueError(f"Ambiguous or missing form RTTI for {form_class}")
        h = candidates[0]
        c = classes[h]
        fields = {f["name"].casefold(): f for f in c["fields"]}
        if isinstance(resource, str) and resource.casefold() != form_class.casefold():
            raise ValueError(f"Form name mismatch at {start:08x}")
        forms.append((address(start), resource, language, c["unit"], form_class, form_name, address(h),
                      dimensions.get("ClientWidth", ""), dimensions.get("ClientHeight", ""), len(nodes)-1,
                      sum(len(n[-1]) for n in nodes), reader.skipped))
        for site, kind, name, path, parent, props, bindings in nodes:
            field = fields.get(name.casefold())
            controls.append((address(site), form_class, path, parent, kind, hex(field["offset"]) if field else "",
                             *(props.get(k, "") for k in ("Left", "Top", "Width", "Height", "Align", "TabOrder"))))
            for location, event, handler in bindings:
                targets = routines[h, handler.casefold()]
                target = address(next(iter(targets))) if len(targets) == 1 else ""
                events.append((address(location), c["unit"], form_class, path, event, handler, target))
    return forms, controls, events
