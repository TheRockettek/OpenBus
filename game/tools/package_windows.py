#!/usr/bin/env python3
"""Stage native Windows executables and their redistributable runtime DLLs."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
PROGRAMS = ("omsi-native", "omsi-core", "omsi-editor", "omsi-timetable", "omsi-human")
# Native operating system imports. Windows API-set DLL names are virtual
# contracts. Never copy them from a developer's System32 directory.
SYSTEM_DLLS = set("""
advapi32 bcrypt cfgmgr32 combase comctl32 comdlg32 crypt32 d3d11 d3d12
d3dcompiler_47 dbghelp dnsapi dwmapi dwrite dxgi gdi32 hid imm32 iphlpapi
kernel32 kernelbase mpr msvcrt ntdll ole32 oleaut32 opengl32 powrprof
psapi rpcrt4 secur32 setupapi shell32 shlwapi ucrtbase user32 userenv
version usp10 winmm winspool wintrust ws2_32 wtsapi32
""".split())


def imports(objdump, file):
    output = subprocess.check_output([objdump, "-p", str(file)], text=True)
    if not re.search(r"file format\s+(?:pei-x86-64|coff-x86-64)\b", output):
        raise ValueError(f"Expected a Windows x64 binary: {file}")
    return re.findall(r"DLL Name:\s+(\S+)", output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--dll-dir", type=Path, action="append", required=True)
    parser.add_argument("--licenses", type=Path, action="append", required=True)
    parser.add_argument("--objdump", default="objdump")
    parser.add_argument("--output", type=Path, required=True, help="New ZIP archive")
    args = parser.parse_args()
    if args.output.suffix.lower() != ".zip" or args.output.exists():
        parser.error("Choose a new .zip path")
    available = {}
    for folder in args.dll_dir:
        for file in folder.glob("*.dll"):
            available.setdefault(file.name.casefold(), file)
    programs = [args.build / (name + ".exe") for name in PROGRAMS]
    for program in programs:
        if not program.is_file():
            raise FileNotFoundError(program)
    selected = {p.name.casefold(): p for p in programs}
    next_files = programs.copy()
    while next_files:
        file = next_files.pop()
        for name in imports(args.objdump, file):
            key = name.casefold()
            if key.startswith(("api-ms-win-", "ext-ms-win-")) or key.removesuffix(".dll") in SYSTEM_DLLS:
                continue
            if key in selected:
                continue
            dependency = available.get(key)
            if dependency is None:
                system = Path(os.environ.get("SystemRoot", "")) / "System32" / name
                if os.name == "nt" and system.is_file():
                    continue
                raise FileNotFoundError(f"{file.name} requires {name}")
            selected[key] = dependency
            next_files.append(dependency)

    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as folder:
        stage = Path(folder)
        for name, file in selected.items():
            shutil.copy2(file, stage / ("OpenBus.exe" if name == "omsi-native.exe" else file.name))
        for name in ("README.md", "LICENSE"):
            shutil.copy2(ROOT / name, stage / name)
        for directory, dependency in (("diligent-licenses", "DiligentCore"),
                                      ("imgui-licenses", "DearImGui"),
                                      ("fsr-licenses", "AMD-FSR1"),
                                      ("meshoptimizer-licenses", "meshoptimizer"),
                                      ("smaa-licenses", "SMAA")):
            notices = args.build / directory
            if notices.is_dir():
                shutil.copytree(notices, stage / "third-party-licenses" / dependency)
        (stage / "WINDOWS.txt").write_text(
            "OpenBus Windows x64\n\nExtract the whole archive. Run OpenBus.exe --menu or specify "
            "--game-dir with the path to your installed OMSI 2 content. Run the other executables "
            "with --help for their command-line options. The built-in desktop renderer requires "
            "a Vulkan graphics driver. The source checkout contains the complete manuals and wiki.\n",
            encoding="utf-8")
        for i, folder in enumerate(args.licenses):
            shutil.copytree(folder, stage / "third-party-licenses" / str(i), dirs_exist_ok=True)
        with zipfile.ZipFile(args.output, "x", compression=zipfile.ZIP_DEFLATED) as archive:
            for file in sorted(stage.rglob("*")):
                if file.is_file():
                    archive.write(file, Path("OpenBus") / file.relative_to(stage))
    print(f"Packaged {len(selected)} executables and dependency DLLs into {args.output}")


if __name__ == "__main__":
    main()
