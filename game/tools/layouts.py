"""Produce packed, file-format-only C++ views for Delphi classes and records."""

from collections import Counter
import re

from delphi import addr, ident, tsv


def cname(name):
    # No C++ reserved identifiers or accidental line continuations.
    return re.sub(r"_+", "_", ident(name)) or "unnamed"


def export_layouts(meta, rtti):
    classes = {int(k): c for k, c in rtti["classes"].items()}
    types = {int(k): t for k, t in rtti["types"].items()}
    bodies = {a: t for a, t in types.items() if t["kind"] == "record" and t["size"]}
    bodies.update({c["type"]: c for c in classes.values()})
    names = {}
    for a, t in bodies.items():
        prefix = cname(t["unit"]) if "unit" in t else "record"
        names[a] = "T_" + prefix + "_" + cname(t["name"])
    counts = Counter(names.values())
    for a, name in names.items():
        if counts[name] > 1:
            names[a] = name + "_" + addr(a)

    excluded = []
    done, pending = set(), set()
    total = 0
    output = [
        "// OMSI local reference layouts from Delphi RTTI. Little-endian storage only.",
        "// An address is an opaque 32-bit value. No native pointers or game code are present.",
        "// Copy bytes into a value before inspecting it. Do not cast unaligned file data.",
        "#ifndef OPENBUS_LOCAL_LAYOUTS_HPP", "#define OPENBUS_LOCAL_LAYOUTS_HPP",
        "#include <cstddef>", "#include <cstdint>", "",
        "namespace openbus::abi32 {", "#pragma pack(push, 1)",
        "struct Address { std::uint32_t value; };",
        "struct Method { Address code, instance; };",
        "template<std::size_t N> struct Bytes { std::byte bytes[N]; };",
        "static_assert(sizeof(Address) == 4 && sizeof(Method) == 8);", "",
    ]

    def storage(a):
        t = types.get(a)
        if not t or not t.get("size"):
            return None
        kind, n = t["kind"], t["size"]
        if kind in {"class", "pointer", "procedure", "classref", "interface", "dynarray",
                    "ansistring", "unicode", "widestring"}:
            return "Address" if n == 4 else None
        if kind == "method" and n == 8:
            return "Method"
        if kind in {"integer", "int64", "wchar", "char", "enumeration"} and n in (1, 2, 4, 8):
            sign = "" if t.get("signed", kind == "int64") else "u"
            return f"std::{sign}int{8*n}_t"
        if kind == "float" and n in (4, 8):
            return "float" if n == 4 else "double"
        if kind == "record" and a in names and a not in pending:
            emit(a)
            return names[a]
        # An x87 80-bit value has no ABI-compatible native long double
        # representation here. Preserve it and fixed arrays as opaque bytes.
        return f"Bytes<{n}>"

    def emit(a):
        nonlocal total
        if a in done:
            return
        pending.add(a)
        name, group = names[a], bodies[a]
        size = group["size"]
        fields = {}
        c = group
        while c is not None:
            for field in c["fields"]:
                offset = field["offset"]
                if offset in fields:
                    excluded.append((addr(a), name, hex(offset), field["name"], "shared offset"))
                else:
                    fields[offset] = field
            c = classes.get(c.get("parent", 0))
        members, checks, seen = [], [], set()
        cursor = 0
        if "vmt" in group:
            members.append("    Address vmt;")
            cursor = 4
        for off, f in sorted(fields.items()):
            width = types.get(f["type"], {}).get("size")
            if not width or off < cursor or off + width > size:
                reason = "unknown width" if not width else "overlap or outside object"
                excluded.append((addr(a), name, hex(off), f["name"], reason))
                continue
            dtype = storage(f["type"])
            if not dtype:
                excluded.append((addr(a), name, hex(off), f["name"], "unknown storage"))
                continue
            if cursor < off:
                members.append(f"    Bytes<{off-cursor}> gap_{cursor:x};")
            member = "f_" + cname(f["name"])
            if member in seen:
                member += f"_at_{off:x}"
            seen.add(member)
            members.append(f"    {dtype} {member};  // +0x{off:x} {cname(f['typename'])}")
            checks.append(f"static_assert(offsetof({name}, {member}) == 0x{off:x});")
            cursor = off + width
        if cursor < size:
            members.append(f"    Bytes<{size-cursor}> gap_{cursor:x};")
        output.extend([f"// RTTI {addr(a)}", f"struct {name} {{", *members, "};",
                       f"static_assert(sizeof({name}) == {size});", *checks, ""])
        total += len(checks)
        pending.remove(a)
        done.add(a)

    for a in sorted(bodies):
        emit(a)
    output.extend(["#pragma pack(pop)", "} // namespace openbus::abi32", "#endif", ""])
    (meta / "layouts.hpp").write_text("\n".join(output), encoding="utf-8")
    tsv(meta / "layout-exclusions.tsv", "rtti owner offset field reason", excluded)
    return dict(layouts=len(done), layout_fields=total, excluded_layout_fields=len(excluded))
