#!/usr/bin/env python3
"""Read the PE32 and Delphi metadata in the local OMSI 2 executable.

Addresses are preferred-image virtual addresses throughout. No execution, patching
or unpacking is involved. The few build-specific addresses are guarded by the
executable digest. RTTI is decoded by following the actual pointers in .text.
"""

from __future__ import annotations

import argparse
from collections import Counter
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import struct
import uuid

import forms


KNOWN = "7de4dee3a03384b53ee5b77e60596886a0374e7edaa1f674648b81b2198f8b18"
KINDS = ("unknown integer char enumeration float shortstring set class method "
         "wchar ansistring widestring variant array record interface int64 "
         "dynarray unicode classref pointer procedure").split()


def addr(value):
    return f"{value:08x}"


def ident(text):
    return re.sub(r"[^A-Za-z0-9_]+", "_", text).strip("_")


def save_json(path, data):
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf8")


def tsv(path, columns, rows):
    with path.open("w", encoding="utf8") as f:
        print(columns.replace(" ", "\t"), file=f)
        for row in rows:
            print(*(re.sub(r"[\x00-\x1f\x7f]", lambda m: repr(m[0])[1:-1], str(v))
                    for v in row), sep="\t", file=f)


@dataclass(frozen=True)
class Section:
    name: str
    va: int
    size: int
    offset: int


class PE:
    """Minimal checked PE32 reader. Only file-backed sections can be addressed."""

    def __init__(self, path):
        raw = path.read_bytes()
        self.digest = hashlib.sha256(raw).hexdigest()
        pe = struct.unpack_from("<I", raw, 0x3C)[0]
        if raw[:2] != b"MZ" or raw[pe:pe+6] != b"PE\0\0\x4c\x01":
            raise ValueError("Expected a Windows i386 executable")
        opt = pe + 24
        if struct.unpack_from("<H", raw, opt)[0] != 0x10B:
            raise ValueError("Expected PE32")
        self.base = struct.unpack_from("<I", raw, opt + 28)[0]
        self.dirs = [struct.unpack_from("<II", raw, opt + 96 + k * 8) for k in range(16)]
        table = opt + struct.unpack_from("<H", raw, pe + 20)[0]
        self.sections = {}
        for i in range(struct.unpack_from("<H", raw, pe + 6)[0]):
            name, size, rva, length, off = struct.unpack_from("<8sIIII", raw, table + 40 * i)
            name = name.rstrip(b"\0").decode("ascii")
            if off + length > len(raw) or rva + size > 64 * 1024 * 1024:
                raise ValueError("Invalid section size")
            self.sections[name] = Section(name, self.base + rva, min(size or length, length), off)
        self.raw = raw
        self.code = [self.sections[name] for name in (".text", ".itext")]
        self.text = self.code[0]

    def off(self, va, count=1):
        for sec in self.sections.values():
            if sec.va <= va and va + count <= sec.va + sec.size:
                return va - sec.va + sec.offset
        raise ValueError(f"Unmapped range {va:08x}+{count:x}")

    def bytes(self, va, count):
        i = self.off(va, count)
        return self.raw[i:i+count]

    def byte(self, va):
        return self.raw[self.off(va)]

    def word(self, va):
        return struct.unpack_from("<H", self.raw, self.off(va, 2))[0]

    def dword(self, va):
        return struct.unpack_from("<I", self.raw, self.off(va, 4))[0]

    def pascal(self, va):
        return self.bytes(va + 1, self.byte(va)).decode("cp1252", "replace")

    def asciiz(self, va):
        start = self.off(va)
        end = self.raw.index(b"\x00", start, start + 1024)
        return self.raw[start:end].decode("ascii", "replace")

    def executable(self, va):
        return any(s.va <= va < s.va + s.size for s in self.code)

    def imports(self):
        for slot, width in ((1, 20), (13, 32)):
            rva, size = self.dirs[slot]
            if not rva:
                continue
            for pos in range(self.base + rva, self.base + rva + size, width):
                if slot == 1:
                    names, _, _, dll, iat = struct.unpack("<5I", self.bytes(pos, width))
                    bias = self.base
                else:
                    flags, dll, _, iat, names, _, _, _ = struct.unpack("<8I", self.bytes(pos, width))
                    bias = self.base if flags & 1 else 0
                if not dll:
                    break
                module = self.asciiz(bias + dll)
                for k in range(0, 0x10000, 4):
                    val = self.dword(bias + (names or iat) + k)
                    if not val:
                        break
                    func = f"#{val & 65535}" if val & (1 << 31) else self.asciiz(bias + val + 2)
                    yield addr(bias + iat + k), module, func, "delay" if slot == 13 else "static"

    def literals(self):
        # Delphi UnicodeString / AnsiString literals carry a 12-byte header,
        # refcount -1 and a length in characters (not in bytes).
        for sec in self.code + [self.sections[".data"]]:
            data = self.bytes(sec.va, sec.size)
            for m in re.finditer(rb"(?:\xb0\x04\x02|\xe4\x04\x01)\x00\xff{4}", data):
                p = m.start()
                if p % 4 or p + 12 > len(data):
                    continue
                width = data[p+2]
                n = struct.unpack_from("<I", data, p+8)[0]
                end = p + 12 + width * n
                if not n or n > 65536 or data[end:end+width] != bytes(width):
                    continue
                encoding = "utf-16le" if width == 2 else "cp1252"
                yield sec.va + p + 12, encoding, data[p+12:end].decode(encoding, "replace")


class Delphi:
    def __init__(self, pe):
        self.pe = pe
        self.types = {}
        self.classes = {}
        self.methods = {}
        self.notes = []
        self.entries = {}
        self.literal_map = {a: (enc, s) for a, enc, s in pe.literals()}
        self.units = []
        self.globals = []
        self.dispatch = []

    def type_info(self):
        pe = self.pe
        section = pe.text
        data = pe.bytes(section.va, section.size)
        for pos in range(0, len(data) - 6, 4):
            a = section.va + pos
            if struct.unpack_from("<I", data, pos)[0] != a + 4:
                continue
            kind = data[pos + 4]
            if not (0 < kind < len(KINDS)):
                continue
            name = pe.pascal(a + 5)
            if not name or not name.isprintable():
                continue
            p = a + 6 + len(name)
            t = dict(name=name, kind=KINDS[kind], body=p)
            self.types[a] = t
            if kind == 7:
                # vmtSelfPtr=-88, vmtTypeInfo=-72, vmtClassName=-56.
                vmt = pe.dword(p)
                start = vmt - 88
                if (pe.dword(start) != vmt or pe.dword(start + 16) != a + 4
                        or pe.pascal(pe.dword(start + 32)) != name):
                    raise ValueError(f"Invalid VMT for {name}")
                unit = pe.pascal(p + 10)
                t.update(unit=unit, vmt=vmt)
                self.classes[start] = dict(name=name, unit=unit, type=a, vmt=vmt,
                                           size=pe.dword(start+36), parent=pe.dword(start+40))
        if not self.classes:
            raise ValueError("No validated Delphi class information found")

    def typename(self, ref):
        if not ref:
            return "untyped"
        return self.types.get(ref, {}).get("name", "type_" + addr(ref))

    def fields(self, pos, count, record):
        pe = self.pe
        if count > 4096:
            raise ValueError("Unexpected field count")
        result = []
        for _ in range(count):
            t = pos if record else pos + 1
            typ = pe.dword(t)
            name = pe.pascal(pos + 9)
            flags = pe.byte(pos + 8 if record else pos)
            result.append(dict(name=name, offset=pe.dword(t+4), type=typ,
                               typename=self.typename(typ), flags=flags))
            pos += 10 + len(name)
            pos += pe.word(pos)
        return result

    def read_types(self):
        pe = self.pe
        for a, t in self.types.items():
            p = t.pop("body")
            kind = t["kind"]
            if kind in ("char", "integer", "enumeration", "wchar"):
                t["size"] = (1, 1, 2, 2, 4, 4)[pe.byte(p)]
                t["signed"] = pe.byte(p) % 2 == 0
                if kind == "enumeration":
                    lo, hi, base = struct.unpack("<iiI", pe.bytes(p + 1, 12))
                    if a == base and 0 <= hi - lo < 4096:
                        s = p + 13
                        t["values"] = {}
                        for i in range(lo, hi + 1):
                            value = pe.pascal(s)
                            t["values"][i] = value
                            s += 1 + len(value)
            elif kind == "set":
                # The ordinal encoding records the storage width. The special
                # 0xff value carries no size or component pointer here.
                width = {1: 1, 3: 2, 5: 4}.get(pe.byte(p))
                if width:
                    t.update(size=width, target=pe.dword(p + 1))
            elif kind == "record":
                t["size"] = pe.dword(p)
                tail = p + 8 + pe.dword(p + 4) * 8
                tail += 1 + 4 * pe.byte(tail)
                t["fields"] = self.fields(tail + 4, pe.dword(tail), True)
            elif kind == "interface":
                unit = pe.pascal(p + 21)
                t.update(size=4, unit=unit, parent=pe.dword(p),
                         iid=str(uuid.UUID(bytes_le=pe.bytes(p+5, 16))),
                         declared=pe.word(p+22+len(unit)))
            elif kind == "array":
                t.update(size=pe.dword(p), count=pe.dword(p+4), target=pe.dword(p+8))
            elif kind == "dynarray":
                # The legacy element pointer can be null for unmanaged
                # elements. The trailing type reference follows the unit.
                unit = pe.pascal(p + 16)
                target = pe.dword(p + 17 + len(unit))
                t.update(size=4, stride=pe.dword(p), unit=unit, target=target)
            elif kind == "pointer":
                t.update(size=4, target=pe.dword(p))
            elif kind == "float":
                t["size"] = (4, 8, 10, 8, 8)[pe.byte(p)]
            elif kind in ("method", "int64"):
                t["size"] = 8
            elif kind == "shortstring":
                t["size"] = 1 + pe.byte(p)
            elif kind == "variant":
                t["size"] = 16
            elif kind != "set":
                t["size"] = 4
        for t in self.types.values():
            if t["kind"] == "dynarray" and t["target"]:
                element = self.types.get(t["target"])
                if not element or element.get("size") != t["stride"]:
                    self.notes.append(f"Unverified array element for {t['name']}")
                    t["target"] = 0
        for start, c in self.classes.items():
            table = pe.dword(start + 20)
            c["fields"] = []
            if table:
                # Skip the legacy published fields. Extended RTTI repeats them
                # along with the remaining fields and their types.
                p = table + 6
                for _ in range(pe.word(table)):
                    p += 7 + pe.byte(p + 6)
                c["fields"] = self.fields(p + 2, pe.word(p), False)
            for field in c["fields"]:
                if field["offset"] >= c["size"]:
                    self.notes.append(f"{c['name']}.{field['name']} outside instance")
            c["parent_name"] = self.classes.get(c["parent"], {}).get("name", "")

    def method(self, start, entry, flags=0, vslot=None):
        pe = self.pe
        c = self.classes[start]
        end = entry + pe.word(entry)
        va = pe.dword(entry + 2)
        name = pe.pascal(entry + 6)
        if not pe.executable(va) or not name.isprintable() or not name:
            raise ValueError(f"Bad method entry at {entry:08x}")
        key = (va, start, name)
        m = dict(name=name, unit=c["unit"], owner=c["name"], owner_addr=start,
                 va=va, descriptor=entry, flags=flags, slot=vslot,
                 symbol=ident(c["unit"]+"_"+c["name"]+"_"+name))
        p = entry + 7 + len(name)
        if p < end and pe.byte(p) == 3:
            result = pe.dword(p+2)
            m.update(result=result, returns=self.typename(result) if result else "void", callconv=pe.byte(p+1),
                     stack=pe.word(p+6), args=[])
            count = pe.byte(p + 8)
            p += 9
            for _ in range(count):
                typ = pe.dword(p+1)
                arg = pe.pascal(p+7)
                m["args"].append(dict(name=arg, type=typ, typename=self.typename(typ),
                                      flags=pe.byte(p), location=pe.word(p+5)))
                p += 8 + len(arg)
                p += pe.word(p)
            if p + pe.word(p) != end:
                raise ValueError(f"Bad argument list at {entry:08x}")
        elif p != end:
            raise ValueError(f"Unknown method format {entry:08x}")
        if "args" in m or key not in self.methods:
            self.methods[key] = m

    def read_methods(self):
        pe = self.pe
        for start in self.classes:
            p = pe.dword(start + 24)
            if not p:
                continue
            n = pe.word(p)
            p += 2
            for _ in range(n):
                self.method(start, p)
                p += pe.word(p)
            for j in range(pe.word(p)):
                item = p + 2 + j * 8
                self.method(start, pe.dword(item), pe.word(item + 4),
                            struct.unpack("<h", pe.bytes(item + 6, 2))[0])

    def add(self, va, symbol, reason):
        if self.pe.executable(va):
            self.entries.setdefault(va, (symbol, reason))

    def dispatch_tables(self):
        """Index class dispatch slots, including methods omitted from extended RTTI."""
        pe = self.pe
        described = {(m["owner_addr"], m["slot"]): m for m in self.methods.values()
                     if m["slot"] is not None and m["slot"] != -12}
        visited = {}

        def walk(header):
            if header in visited:
                return visited[header]
            c = self.classes[header]
            virtual, dynamic = {}, {}
            if c["parent"]:
                parent, inherited = walk(c["parent"])
                virtual.update(parent)
                dynamic.update(inherited)

            def slot(source, base, location, key, label):
                va = pe.dword(location)
                if not pe.executable(va):
                    raise ValueError(f"Invalid {source} destination {va:08x}")
                prefix = c["unit"] + "_" + c["name"] + "_"
                self.add(va, ident(prefix + label), source)
                self.dispatch.append((addr(location), addr(header), c["unit"], c["name"],
                                      source, addr(base), key, addr(va), label))

            # The eleven negative entries correspond to TObject's virtual
            # methods. The first non-code word ends the positive slots.
            base = c["vmt"]
            for i in range(-11, 512):
                pos = base + 4 * i
                target = pe.dword(pos)
                if not pe.executable(target) or target % 4:
                    if i < 0 or i in virtual:
                        raise ValueError(f"Short VMT for {c['name']}")
                    break
                method = described.get((header, i))
                if method and target in (method["va"], 0x404CAC):
                    virtual[i] = method["name"]
                label = virtual.setdefault(i, f"virtual_{i:03d}")
                slot("vmt", base, pos, i, label)
            else:
                raise ValueError(f"Unterminated VMT for {c['name']}")

            # Dynamic methods and Windows message handlers use parallel
            # arrays of signed 16-bit IDs and unaligned 32-bit addresses.
            table = pe.dword(header + 28)
            if table:
                n = pe.word(table)
                for i in range(n):
                    key = struct.unpack("<h", pe.bytes(table + 2 + 2 * i, 2))[0]
                    pos = table + 2 + 2 * n + 4 * i
                    method = described.get((header, key))
                    if method and method["va"] == pe.dword(pos):
                        dynamic[key] = method["name"]
                    label = dynamic.setdefault(key, f"dispatch_{key & 0xffff:04x}")
                    slot("dynamic", table, pos, key, label)

            # Interface entries can share a vtable. Here the deduplicated
            # pointer arrays are contiguous immediately before the table.
            table = pe.dword(header + 4)
            if table:
                n = pe.dword(table)
                if not 1 <= n <= 64:
                    raise ValueError("Invalid interface count")
                pointers = sorted({pe.dword(table + 20 + 28 * i) for i in range(n)})
                for j, (base, end) in enumerate(zip(pointers, pointers[1:] + [table])):
                    if (end - base) % 4 or not 12 <= end - base <= 4096:
                        raise ValueError("Invalid interface vtable")
                    for i, pos in enumerate(range(base, end, 4)):
                        # Unlike regular code, interface adjustment thunks
                        # are packed and need not start on a four-byte boundary.
                        stub = pe.bytes(pe.dword(pos), 2)
                        if stub not in (b"\x83\x44", b"\x81\x44", b"\x83\xc0"):
                            raise ValueError(f"Unexpected interface thunk at {pos:08x}")
                        slot("interface", base, pos, i, f"interface_{j:02d}_{i:03d}")
            visited[header] = (virtual, dynamic)
            return visited[header]

        for header in self.classes:
            walk(header)

    def discover(self, mcp):
        pe = self.pe
        for m in self.methods.values():
            self.add(m["va"], m["symbol"], "rtti")
        if pe.digest == KNOWN:
            self.add(0x84F3D8, "OMSI_DelphiMain", "forms_startup")
            for va, name in {
                0x404698: "Delphi_CurrentExceptionObject",
                0x404C18: "Delphi_Cos",
                0x4079F4: "Delphi_NotifyReraise",
                0x407ABC: "Delphi_NotifyExceptionEnd",
                0x407AF8: "Delphi_HandleAnyException",
                0x407C24: "Delphi_HandleTypedException",
                0x407E54: "Delphi_ExceptionCleanup",
                0x407EFC: "Delphi_Reraise",
                0x407F50: "Delphi_DoneExcept",
                0x45A370: "Delphi_IntPower",
                0x77B6E0: "mc_mapclass_PrepareMapTile",
                0x7F0E5C: "mc_hilfsfunktionen_TileOffset",
                0x7F24B0: "mc_hilfsfunktionen_GridFraction",
                0x7F26A0: "mc_hilfsfunktionen_GridLatitude",
                0x7F283C: "mc_hilfsfunktionen_TileWidth",
                0x802794: "mc_logging_WriteAnsiLog",
                0x40509C: "Delphi_AssignFile",
                0x4052A0: "Delphi_BlockRead",
                0x4052C0: "Delphi_BlockWrite",
                0x40541C: "Delphi_FillChar",
                0x406048: "Delphi_ResetFile",
                0x406064: "Delphi_RewriteFile",
                0x406DC8: "Delphi_IsInstance",
                0x407168: "Delphi_FreeInstance",
                0x4071C0: "Delphi_BeforeDestruction",
                0x40884C: "Delphi_AnsiStringAddRef",
                0x4088E0: "Delphi_UnicodeFromBuffer",
                0x409004: "Delphi_ConcatAnsi",
                0x409958: "Delphi_UnicodeSubstring",
                0x410280: "Delphi_GetProcAddress",
                0x422C98: "Delphi_FileExists",
                0x424EC4: "Delphi_FloatToStr",
                0x424F2C: "Delphi_FloatToStrF",
                0x47622C: "Vcl_Graphics_TBitmap_GetCanvas",
                0x48F0D0: "Vcl_Controls_TControl_GetText",
                0x48F12C: "Vcl_Controls_TControl_SetText",
                0x49828C: "Vcl_Controls_TWinControl_GetHandle",
                0x562AF8: "mc_criticalsection_Enter",
                0x562B30: "mc_criticalsection_Leave",
                0x5680C8: "Direct3D9_MakeVector",
                0x64CBB0: "mc_tutorialInterface_SetVehicleVariable",
                0x64CC30: "mc_tutorialInterface_GetVehicleVariable",
                0x64CF98: "mc_tutorialInterface_RemoveCommand",
                0x64D004: "mc_tutorialInterface_AddCommand",
                0x64D050: "mc_tutorialInterface_WaitForCommand",
                0x64D0F4: "mc_tutorialInterface_CommandResult",
                0x76BB14: "mc_language_LookupText",
                0x404718: "Delphi_ErrorAt",
                0x404724: "Delphi_DispatchRuntimeError",
                0x4052E0: "Delphi_CloseFile",
                0x405338: "Delphi_FileEof",
                0x405380: "Delphi_FilePosition",
                0x4053D0: "Delphi_FileSize",
                0x405C58: "Delphi_ReadAnsiString",
                0x405ECC: "Delphi_ReadLineEnd",
                0x406530: "Delphi_WriteUnicodeString",
                0x406538: "Delphi_WriteUnicodeStringWidth",
                0x40673C: "Delphi_WriteLineEnd",
                0x406E68: "Delphi_CallDynamicMethod",
                0x407118: "Delphi_ClassCreate",
                0x407170: "Delphi_AfterConstruction",
                0x407E8C: "Delphi_RaiseException",
                0x4085B4: "Delphi_HaltWithCode",
                0x4085C0: "Delphi_AbortAtCaller",
                0x4086AC: "Delphi_NewUnicodeString",
                0x4086EC: "Delphi_NewAnsiString",
                0x408BD4: "Delphi_AssignAnsiString",
                0x408C1C: "Delphi_CopyAnsiString",
                0x409088: "Delphi_ConcatAnsiStringN",
                0x4091D0: "Delphi_AnsiStringToPChar",
                0x40951C: "Delphi_UnicodeToPWideChar",
                0x40AAD4: "Delphi_ClearDynArray",
                0x561760: "Direct3D9_CreateInterface",
                0x6427B8: "mc_situation_SaveSituation",
                0x64307C: "mc_situation_LoadSituation",
                0x7EF7E4: "mc_hilfsfunktionen_ReadUnicodeLine",
                0x7EFA4C: "mc_hilfsfunktionen_WriteUnicodeLine",
                0x404630: "Delphi_FreeMem",
                0x404770: "Delphi_RuntimeError",
                0x404788: "Delphi_CheckIOResult",
                0x4048B4: "Delphi_Move",
                0x404B58: "Delphi_Random",
                0x404BF8: "Delphi_Exp",
                0x404C28: "Delphi_Sin",
                0x404C5C: "Delphi_ArcTan",
                0x404C6C: "Delphi_Sqrt",
                0x404C7C: "Delphi_Round",
                0x404C88: "Delphi_Trunc",
                0x404CAC: "Delphi_AbstractError",
                0x40695C: "Delphi_RangeError",
                0x406964: "Delphi_OverflowError",
                0x407DAC: "Delphi_HandleFinally",
                0x408488: "Delphi_Halt",
                0x408758: "Delphi_ClearUnicodeString",
                0x40877C: "Delphi_ClearAnsiString",
                0x4087B8: "Delphi_ClearUnicodeStrings",
                0x4087E8: "Delphi_ClearAnsiStrings",
                0x40883C: "Delphi_StringAddRef",
                0x408B38: "Delphi_AssignUnicodeString",
                0x408B80: "Delphi_CopyUnicodeString",
                0x409150: "Delphi_EqualAnsiString",
                0x4092CC: "Delphi_UnicodeToAnsi",
                0x4095F4: "Delphi_AnsiToUnicode",
                0x409730: "Delphi_AppendUnicode",
                0x409788: "Delphi_ConcatUnicode",
                0x409810: "Delphi_ConcatUnicodeN",
                0x4098C0: "Delphi_CompareUnicodeString",
                0x409920: "Delphi_EqualUnicodeString",
                0x40A7FC: "Delphi_ArrayLength",
                0x40A804: "Delphi_ArrayHigh",
                0x40A814: "Delphi_ResizeDynArray",
                0x40A9B0: "Delphi_SetDynArrayLength",
                0x40C050: "Delphi_ReleaseInterface",
                0x40C068: "Delphi_AssignInterface",
                0x40C5D4: "Delphi_LoadResourceString",
                0x40C8B8: "Delphi_InitExe",
                0x422180: "Delphi_IntToStr",
                0x4221A8: "Delphi_Int64ToStr",
                0x42237C: "Delphi_StrToInt",
                0x424F68: "Delphi_StrToFloat",
                0x45A3EC: "Delphi_ArcSin",
                0x45A644: "Delphi_Sign",
                0x55618C: "Vcl_Forms_SetApplicationTitle",
                0x5D13CC: "mc_exprcalc_PopNumber",
                0x5D13E0: "mc_exprcalc_PushNumber",
                0x5D13F4: "mc_exprcalc_PopString",
                0x5D1418: "mc_exprcalc_PushString",
                0x5D1E68: "mc_exprcalc_ParseScript",
                0x6793A8: "OMSI_Init3D",
                0x7D2604: "mc_roadvehicle_LookupRouteIndex",
                0x7D26F0: "mc_roadvehicle_LookupTerminusIndex",
                0x7D27DC: "mc_roadvehicle_LookupBusstopString",
                0x7D28DC: "mc_roadvehicle_LookupRouteBusstopIdent",
                0x7D29E8: "mc_roadvehicle_LookupTerminusString",
                0x7EF5F0: "mc_hilfsfunktionen_Trim",
                0x7F0AA0: "mc_hilfsfunktionen_LinearInterpolate",
                0x7F21C0: "mc_hilfsfunktionen_NrSpecRandom",
                0x8022C0: "mc_logging_WriteLog",
            }.items():
                self.add(va, name, "inferred")
            # Direct calls in the out-of-line exception paths of this build.
            for target in (0x430d70, 0x45e5e8, 0x631378):
                self.add(target, "", "handler_call")
            # The VCL initialization sequence passes a form class in EDX
            # and the address of its global object reference in ECX.
            def form(site, indirect, cls):
                target = pe.dword(indirect)
                if not pe.sections[".bss"].va <= target < pe.sections[".idata"].va:
                    raise ValueError(f"Unexpected VCL variable at {site:08x}")
                self.globals.append((addr(site), addr(indirect), addr(target), cls["unit"],
                                    cls["name"], addr(cls["type"])))
            app = next(c for c in self.classes.values() if c["name"] == "TApplication" and c["unit"] == "Vcl.Forms")
            form(0x84f3e9, pe.dword(0x84f3eb), app)
            start = 0x84f402
            for m in re.finditer(rb"\x8b\x0d(.{4})\x8b\x03\x8b\x15(.{4})\xe8(.{4})",
                                 pe.bytes(start, 0x84f753-start), re.S):
                if start + m.end() + int.from_bytes(m[3], "little", signed=True) != 0x5567ac:
                    continue
                cls = self.classes[int.from_bytes(m[2], "little")]
                form(start + m.start(), int.from_bytes(m[1], "little"), cls)
            n, init, _, _, units, names = struct.unpack("<6I", pe.bytes(0x840e38, 24))
            for _ in range(units):
                unit = pe.pascal(names)
                self.units.append(unit)
                names += 1 + len(unit)
            for i in range(n):
                for delta, name in ((0, "initialize"), (4, "finalize")):
                    target = pe.dword(init + i * 8 + delta)
                    self.add(target, f"Delphi_{name}_{i:03}", "unit_table")
            self.dispatch_tables()
        if mcp:
            for f in json.loads(mcp.read_text(encoding="utf8")):
                self.add(int(f["address"], 16), "", "mcp")
        for s in pe.code:
            for m in re.finditer(rb"\x55\x8b\xec", pe.bytes(s.va, s.size)):
                if m.start() % 4 == 0:
                    self.add(s.va + m.start(), "", "prologue")

    def flows(self):
        """Recover only verified inline tables and push/ret finally continuations."""
        pe = self.pe
        data = pe.bytes(pe.text.va, pe.text.size)
        for m in re.finditer(rb"\xc3\xe9(.{4})(\xeb.|\xe9.{4})", data, re.S):
            source = pe.text.va + m.start()
            end = pe.text.va + m.end()
            target = end + int.from_bytes(m[2][1:], "little", signed=True)
            if not (pe.text.va + 5 <= target < source):
                continue
            if pe.byte(target-5) == 0x68 and pe.dword(target-4) == end:
                # The exception stub jumps backwards to the same cleanup code,
                # whose normal caller explicitly pushed the continuation.
                yield addr(source), addr(end), "finally"
        for m in re.finditer(rb"\xff\x24[\x85\x8d\x95\x9d\xad\xb5\xbd](....)", data, re.S):
            source = pe.text.va + m.start()
            p = source + 7
            if pe.dword(source + 3) != p:
                continue
            targets = []
            while len(targets) < 2048:
                dest = pe.dword(p + len(targets) * 4)
                if not p < dest < p + 0x20000 or not pe.executable(dest):
                    break
                targets.append(dest)
                if p + 4 * len(targets) >= min(targets):
                    break
            if targets and p + 4 * len(targets) == min(targets):
                for target in sorted(set(targets)):
                    yield addr(source), addr(target), "switch"

    def handlers(self):
        """Locate Delphi FS-chain registrations and decode their compiler stubs."""
        pe = self.pe
        if pe.digest != KNOWN:
            return
        code = pe.bytes(pe.text.va, pe.text.size)
        # PUSH stub; PUSH FS:[zero]; MOV FS:[zero],ESP
        pattern = rb"\x68(.{4})\x64\xff([\x30-\x37])\x64\x89([\x20-\x27])"
        for match in re.finditer(pattern, code, re.S):
            site = pe.text.va + match.start()
            stub = int.from_bytes(match[1], "little")
            if match[2][0] - match[3][0] != 16 or not pe.executable(stub) or pe.byte(stub) != 0xe9:
                continue
            def relative(pos, width):
                return pos + width + int.from_bytes(pe.bytes(pos, width), "little", signed=True)
            dispatch = relative(stub+1, 4)
            entries = []
            if dispatch == 0x407dac:
                width = {0xeb: 1, 0xe9: 4}.get(pe.byte(stub+5))
                if not width:
                    raise ValueError(f"Unrecognized finally stub {stub:08x}")
                entries.append(("finally", 0, stub+5, relative(stub+6, width)))
            elif dispatch == 0x407c24:
                count = pe.dword(stub+5)
                if count < 1 or count > 256:
                    raise ValueError(f"Unexpected exception table size at {stub:08x}")
                for i in range(count):
                    record = stub + 9 + i*8
                    cls, dest = pe.dword(record), pe.dword(record+4)
                    if cls and cls not in self.classes:
                        raise ValueError(f"Unrecognized exception class at {record:08x}")
                    entries.append(("on" if cls else "else", cls, record+4, dest))
            elif dispatch in (0x407af8, 0x407e54):
                entries.append(("except" if dispatch == 0x407af8 else "runtime", 0, stub, stub+5))
            else:
                continue
            for kind, cls, reference, dest in entries:
                if not pe.executable(dest):
                    raise ValueError(f"Exception target outside program at {site:08x}")
                yield (addr(site), addr(stub), addr(dispatch), kind, addr(cls),
                       self.classes[cls]["name"] if cls else "", addr(reference), addr(dest))

    def platform_types(self, output, imports):
        """Check the flattened COM vtables against the executable's interface inheritance."""
        tables = {}
        supplemental = []
        if self.pe.digest == KNOWN:
            lines = Path(__file__).with_name("win32-abi.tsv").read_text(encoding="utf8").splitlines()
            imported = {(dll.casefold(), name) for _, dll, name, _ in imports}
            for line in lines[1:]:
                row = line.split("\t")
                owner, offset, name, convention, result, args = row
                if offset == "-":
                    if (owner, name) not in imported:
                        raise ValueError(f"Unknown platform import {owner}!{name}")
                    supplemental.append(row)
                else:
                    slots = tables.setdefault(owner, [])
                    if int(offset, 16) != 4 * len(slots) or not args.startswith("self:"+owner+"*"):
                        raise ValueError(f"Unexpected interface slot {owner}+{offset}")
                    slots.append(row)
        rows = []
        for a, t in self.types.items():
            if t["kind"] != "interface":
                continue
            name = t["name"]
            parent = self.types.get(t["parent"], {}).get("name", "")
            seen = set()
            total = 0
            ancestor = a
            while ancestor:
                if ancestor in seen or ancestor not in self.types or self.types[ancestor]["kind"] != "interface":
                    raise ValueError(f"Invalid interface parent for {name}")
                seen.add(ancestor)
                total += self.types[ancestor]["declared"]
                ancestor = self.types[ancestor]["parent"]
            if name in tables and len(tables[name]) != total:
                raise ValueError(f"Unexpected {name} slot count")
            rows.append((addr(a), t["unit"], name, t["iid"], parent, t["declared"], total,
                         len(tables.get(name, []))))
        if set(tables).difference(row[2] for row in rows):
            raise ValueError("Platform table has no interface declaration")
        tsv(output / "interfaces.tsv", "rtti unit name iid parent declared total modeled", rows)
        slots = [slot for table in tables.values() for slot in table]
        tsv(output / "win32-abi.tsv", "owner offset name convention result parameters", supplemental + slots)
        return dict(platform_imports=len(supplemental), directx_interfaces=len(tables),
                    directx_slots=len(slots))

    def export(self, output):
        output.mkdir(exist_ok=True, parents=True)
        methods = sorted(self.methods.values(), key=lambda m: m["va"])
        imports = list(self.pe.imports())
        windows, controls, events = forms.tables(self.pe, self.classes, methods)
        meta = dict(sha256=self.pe.digest, base=addr(self.pe.base), classes=len(self.classes),
                    types=len(self.types), methods=len(methods),
                    method_addresses=len({m["va"] for m in methods}),
                    fields=sum(len(c["fields"]) for c in self.classes.values()),
                    strings=len(self.literal_map), imports=len(imports),
                    units=len(self.units), globals=len(self.globals),
                    forms=len(windows), components=len(controls), event_bindings=len(events),
                    event_methods=len({row[-1] for row in events if row[-1]}),
                    dispatch_slots=Counter(row[4] for row in self.dispatch),
                    typed_dynamic_arrays=sum(t["kind"]=="dynarray" and bool(t["target"]) for t in self.types.values()),
                    seeds=Counter(kind for _, kind in self.entries.values()),
                    notes=self.notes)
        handlers = list(self.handlers())
        tsv(output / "registrations.tsv", "site stub dispatch kind class_header class reference entry", handlers)
        meta["exception_entries"] = Counter(row[3] for row in handlers)
        meta.update(self.platform_types(output, imports))
        save_json(output / "summary.json", meta)
        save_json(output / "rtti.json", dict(classes=self.classes, types=self.types, methods=methods))
        tsv(output / "forms.tsv", "address resource language unit class name header width height controls events skipped_bytes", windows)
        tsv(output / "controls.tsv", "address form path parent class offset left top width height align tab_order", controls)
        tsv(output / "events.tsv", "site unit form path event handler target", events)
        tsv(output / "globals.tsv", "site pointer variable unit class type", self.globals)
        tsv(output / "dispatch.tsv", "pointer header unit class table base slot target label", self.dispatch)
        if self.pe.digest == KNOWN:
            tsv(output / "op-targets.tsv", "opcode pointer target",
                ((i, addr(p), addr(self.pe.dword(p)))
                 for i in range(48) for p in [0x5D4C2F + i * 4]))
        tsv(output / "arrays.tsv", "address unit name stride target element",
            ((addr(a), t["unit"], t["name"], t["stride"], addr(t["target"]),
              self.typename(t["target"]) if t["target"] else "")
             for a, t in self.types.items() if t["kind"] == "dynarray"))
        tsv(output / "flows.tsv", "source target kind", self.flows())
        tsv(output / "imports.tsv", "iat dll name binding", imports)
        tsv(output / "seeds.tsv", "address name source",
            ((addr(a), name, kind) for a, (name, kind) in sorted(self.entries.items())))
        tsv(output / "strings.tsv", "address encoding value",
            ((addr(a), enc, txt) for a, (enc, txt) in self.literal_map.items()))
        tsv(output / "classes.tsv", "header vmt unit class parent bytes",
            ((addr(h), addr(c["vmt"]), c["unit"], c["name"], c["parent_name"], c["size"])
             for h, c in self.classes.items()))
        tsv(output / "fields.tsv", "unit class offset type name",
            ((c["unit"], c["name"], hex(f["offset"]), f["typename"], f["name"])
             for c in self.classes.values() for f in c["fields"]))
        tsv(output / "records.tsv", "rtti record bytes offset type name",
            ((addr(a), t["name"], t["size"], hex(f["offset"]), f["typename"], f["name"])
             for a, t in self.types.items() for f in t.get("fields", [])))
        tsv(output / "enums.tsv", "rtti enum value name",
            ((addr(a), t["name"], i, v) for a, t in self.types.items() for i, v in t.get("values", {}).items()))
        tsv(output / "methods.tsv", "address unit class method returns parameters descriptor",
            ((addr(m["va"]), m["unit"], m["owner"], m["name"], m.get("returns", "?"),
              ", ".join(a["name"]+": "+a["typename"] for a in m.get("args", [])),
              addr(m["descriptor"])) for m in methods))
        (output / "units.txt").write_text("\n".join(self.units)+"\n", encoding="utf8")
        print(json.dumps(meta, indent=2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--mcp", type=Path, help="functions.json from the same Ghidra MCP target")
    args = parser.parse_args()
    pe = PE(args.exe)
    if args.mcp and pe.digest != KNOWN:
        parser.error("The supplied MCP data is for a different build")
    d = Delphi(pe)
    d.type_info()
    d.read_types()
    d.read_methods()
    d.discover(args.mcp)
    d.export(args.output)


if __name__ == "__main__":
    main()
